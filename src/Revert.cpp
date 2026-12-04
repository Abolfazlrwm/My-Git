// 'mygit revert': an inverse commit. The three-way machinery built for
// merge does the work with its roles remapped - the base is the commit
// being undone, ours is HEAD, theirs is that commit's parent - so the
// commit's own edits get unwound on top of the current tree. A clean
// reversal auto-commits (hook-free, like the merge commit); touching
// edits leave git-style markers and an honest report, resolved with
// 'mygit add' + 'mygit commit -m' like a conflicted merge. The reversal
// commit has a single parent, so no merge-state files are involved.
#include "MyGit.hpp"
#include "Merge.hpp"
#include "Term.hpp"

#include <iostream>
#include <fstream>
#include <filesystem>
#include <map>
#include <set>
#include <vector>

using namespace std;

namespace fs = std::filesystem;

bool MyGit::revert(const string &name, int mainline)
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return false;
    }
    if (merge_in_progress())
    {
        cerr << "error: a merge is in progress; conclude it ('mygit commit') "
             << "or back out ('mygit merge --abort') before reverting" << endl;
        return false;
    }

    const string head_hash = get_head_commit_hash();
    if (head_hash.empty())
    {
        cerr << "error: the current branch has no commits; nothing to revert onto." << endl;
        return false;
    }

    string kind;
    const string target = resolve_target(name, kind);
    if (target.empty())
    {
        cerr << "error: bad revision '" << name << "'; revert wants a branch, "
             << "a tag, a remote-tracking ref or a commit id/prefix." << endl;
        return false;
    }

    const Commit target_c = load_commit_object(target);
    if (target_c.id.empty())
    {
        cerr << "error: cannot load commit '" << name << "'." << endl;
        return false;
    }

    // the pre-image side: for a merge commit, git refuses without -m and
    // the same honesty applies here - 1 keeps the first parent's line,
    // 2 the second. A -m on a plain commit is a spelling mistake.
    string parent = target_c.parent_id;
    if (!target_c.second_parent_id.empty())
    {
        if (mainline == 0)
        {
            cerr << "error: '" << target_c.id.substr(0, 7)
                 << "' is a merge commit; pass -m 1 (or -m 2) to pick "
                 << "which line to revert." << endl;
            return false;
        }
        if (mainline == 1)
            parent = target_c.parent_id;
        else if (mainline == 2)
            parent = target_c.second_parent_id;
        else
        {
            cerr << "error: -m must be 1 or 2." << endl;
            return false;
        }
        if (parent.empty())
        {
            cerr << "error: that mainline parent does not exist." << endl;
            return false;
        }
    }
    else if (mainline != 0)
    {
        cerr << "error: -m makes no sense on a non-merge commit." << endl;
        return false;
    }

    // a real revert rewrites files; unstaged work would be stomped, the
    // same guard checkout and merge share
    if (working_tree_dirty())
    {
        cerr << "error: cannot revert: your working tree has unstaged changes; "
             << "commit or 'mygit restore' them first" << endl;
        return false;
    }

    const Commit ours_c = load_commit_object(head_hash);
    const Commit parent_c = parent.empty() ? Commit{} : load_commit_object(parent);

    // every path any of the three snapshots mentions
    set<string> paths;
    for (const auto &tree : {target_c.files, ours_c.files, parent_c.files})
        for (const auto &item : tree)
            paths.insert(item.first);

    auto object_of = [&](const map<string, string> &tree, const string &path)
    {
        return read_file(objects_dir + "/" + tree.at(path));
    };

    map<string, string> merged_index;
    vector<pair<string, string>> conflicts; // kind, path
    vector<string> removed;                 // un-added: the commit created it
    vector<string> restored;                // rewritten with the pre-commit content
    vector<string> auto_merged;             // textual three-way, clean
    bool touched_disk = false;

    for (const string &path : paths)
    {
        const bool has_b = target_c.files.count(path) > 0;
        const bool has_o = ours_c.files.count(path) > 0;
        const bool has_t = parent_c.files.count(path) > 0;
        const string hb = has_b ? target_c.files.at(path) : "";
        const string ho = has_o ? ours_c.files.at(path) : "";
        const string ht = has_t ? parent_c.files.at(path) : "";

        if (!has_o && !has_t)
            continue; // the commit added it, HEAD already removed it: stay gone
        if (has_o && has_t && ho == ht)
        {
            merged_index[path] = ho; // HEAD already matches the pre-commit state
            continue;
        }
        if (has_b && hb == ht)
        {
            // the commit never changed this path; whatever HEAD carries stands
            if (has_o)
                merged_index[path] = ho;
            continue;
        }

        if (has_o && !has_t)
        {
            // parent lacked it, HEAD has it: the commit added it
            if (has_b && ho == hb)
            {
                error_code ec;
                fs::remove(path, ec); // untouched since: undo the add
                removed.push_back(path);
                touched_disk = true;
                continue;
            }
            if (!has_b)
            {
                merged_index[path] = ho; // unrelated later add; not this commit's work
                continue;
            }
            // HEAD went on to modify the commit's file: a real conflict
            merged_index[path] = ho; // Version HEAD left in the tree
            conflicts.push_back({"delete-modify", path});
            continue;
        }

        if (!has_o && has_t)
        {
            // parent had it, HEAD doesn't
            if (!has_b)
            {
                write_file(path, object_of(parent_c.files, path));
                merged_index[path] = ht; // the commit deleted it: undo the deletion
                restored.push_back(path);
                touched_disk = true;
                continue;
            }
            // the commit modified it and HEAD later deleted the whole file
            write_file(path, object_of(parent_c.files, path));
            merged_index[path] = ht; // pre-commit version left in the tree
            conflicts.push_back({"modify-delete", path});
            continue;
        }

        // both sides present with different content: textual three-way
        const string base_text = has_b ? object_of(target_c.files, path) : "";
        const string ours_text = object_of(ours_c.files, path);
        const string theirs_text = object_of(parent_c.files, path);
        merging::MergeResult m =
            merging::three_way(base_text, ours_text, theirs_text,
                               "HEAD", "parent of " + target_c.id.substr(0, 7));
        write_file(path, m.text);
        const string merged_hash = hash_content(m.text);
        write_file(objects_dir + "/" + merged_hash, m.text);
        merged_index[path] = merged_hash;
        touched_disk = true;
        if (m.clean)
            auto_merged.push_back(path);
        else
            conflicts.push_back({"content", path});
    }

    // the informational lines first, verdict after - same shape as merge
    for (const string &path : removed)
        cout << "Removed " << path << endl;
    for (const string &path : restored)
        cout << "Restored " << path << " from before the commit" << endl;
    for (const string &path : auto_merged)
        cout << "Auto-merging " << path << endl;
    for (const auto &item : conflicts)
    {
        if (item.first == "content")
            cout << term::red() << "CONFLICT (content): Merge conflict in "
                 << item.second << term::reset() << endl;
        else if (item.first == "delete-modify")
            cout << term::red()
                 << "CONFLICT (modify/delete): " << item.second
                 << " added by " << target_c.id.substr(0, 7)
                 << " and modified in HEAD. Version HEAD left in the tree."
                 << term::reset() << endl;
        else if (item.first == "modify-delete")
            cout << term::red()
                 << "CONFLICT (modify/delete): " << item.second
                 << " deleted in HEAD and was modified by "
                 << target_c.id.substr(0, 7)
                 << ". Version from before it left in the tree."
                 << term::reset() << endl;
    }

    if (!conflicts.empty())
    {
        // the markers stay in the tree and the merged index keeps the
        // resolutions' stage; the same conflicts file a merge writes lets
        // status list the unmerged paths and 'mygit commit' refuse until
        // every path is staged. The reversal commit is single-parent, so
        // a plain 'mygit add' + 'mygit commit -m' finishes it - no
        // merge-state files to clean up
        ofstream f(conflicts_file.c_str());
        for (const auto &item : conflicts)
            f << item.first << " " << item.second << "\n";
        save_index(merged_index);
        cout << "Automatic revert failed; fix conflicts and then commit the result." << endl;
        return false;
    }

    if (!touched_disk && merged_index == ours_c.files)
    {
        cout << "Nothing to revert; HEAD already matches the state before "
             << target_c.id.substr(0, 7) << "." << endl;
        return false;
    }

    save_index(merged_index);
    // hook-free, like the merge commit: only an explicit 'mygit commit'
    // passes the pre-commit gate
    return commit_with_parents("Revert \"" + target_c.message + "\"", "", false);
}
