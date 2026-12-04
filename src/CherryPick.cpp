// 'mygit cherry-pick': reapply one commit's change on top of the current
// branch. The three-way machinery built for merge and revert does the
// work with its roles remapped - the base is the picked commit's parent
// (the pre-image), ours is HEAD, theirs is the picked commit - so exactly
// that commit's edits land on top of the current tree, never the whole
// file. A clean pick auto-commits (hook-free, like the merge commit)
// under the original message with a "(cherry picked from <hash>)"
// trailer; touching edits leave git-style markers, the shared conflicts
// file and a CHERRY_PICK_HEAD state marker, resolved with 'mygit add' +
// 'mygit commit -m' like a conflicted revert, or backed out with
// 'cherry-pick --abort'. The resolution commit is single-parent, so no
// merge state is involved.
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

bool MyGit::cherry_pick(const string &name, int mainline)
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return false;
    }
    if (merge_in_progress())
    {
        cerr << "error: a merge is in progress; conclude it ('mygit commit') "
             << "or back out ('mygit merge --abort') before cherry-picking" << endl;
        return false;
    }
    if (file_exists(cherry_pick_file))
    {
        cerr << "error: a cherry-pick is already in progress; resolve it "
             << "('mygit add', then 'mygit commit -m') or back out "
             << "('mygit cherry-pick --abort')." << endl;
        return false;
    }

    const string head_hash = get_head_commit_hash();
    if (head_hash.empty())
    {
        cerr << "error: the current branch has no commits; nothing to pick onto." << endl;
        return false;
    }

    string kind;
    const string target = resolve_target(name, kind);
    if (target.empty())
    {
        cerr << "error: bad revision '" << name << "'; cherry-pick wants a branch, "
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
    // the same honesty applies here - 1 takes the first parent's line as
    // the base, 2 the second. A -m on a plain commit is a spelling mistake
    string parent = target_c.parent_id;
    if (!target_c.second_parent_id.empty())
    {
        if (mainline == 0)
        {
            cerr << "error: '" << target_c.id.substr(0, 7)
                 << "' is a merge commit; pass -m 1 (or -m 2) to pick "
                 << "which line to take." << endl;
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

    // a real pick rewrites files; unstaged work would be stomped, the
    // same guard checkout and merge share
    if (working_tree_dirty())
    {
        cerr << "error: cannot cherry-pick: your working tree has unstaged changes; "
             << "commit or 'mygit restore' them first" << endl;
        return false;
    }

    const Commit ours_c = load_commit_object(head_hash);
    const Commit base_c = parent.empty() ? Commit{} : load_commit_object(parent);
    const string short_id = target_c.id.substr(0, 7);

    // every path any of the three snapshots mentions
    set<string> paths;
    for (const auto &tree : {target_c.files, ours_c.files, base_c.files})
        for (const auto &item : tree)
            paths.insert(item.first);

    auto object_of = [&](const map<string, string> &tree, const string &path)
    {
        return read_file(objects_dir + "/" + tree.at(path));
    };

    map<string, string> merged_index;
    vector<pair<string, string>> conflicts; // kind, path
    vector<string> auto_merged;             // textual three-way, clean
    bool touched_disk = false;

    for (const string &path : paths)
    {
        const bool has_b = base_c.files.count(path) > 0;
        const bool has_o = ours_c.files.count(path) > 0;
        const bool has_t = target_c.files.count(path) > 0;
        const string hb = has_b ? base_c.files.at(path) : "";
        const string ho = has_o ? ours_c.files.at(path) : "";
        const string ht = has_t ? target_c.files.at(path) : "";

        if (!has_o && !has_t)
            continue; // HEAD lacks it, the commit lacks it: stay gone
        if (has_o && has_t && ho == ht)
        {
            merged_index[path] = ho; // the pick's result is already here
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
            // HEAD has it, the commit does not: the commit deleted it
            if (has_b && ho == hb)
            {
                error_code ec;
                fs::remove(path, ec); // untouched since: apply the delete
                touched_disk = true;
                continue;
            }
            if (!has_b)
            {
                merged_index[path] = ho; // unrelated later add; not this commit's work
                continue;
            }
            // HEAD went on to modify a file the commit deleted: a real conflict
            merged_index[path] = ho; // Version HEAD left in the tree
            conflicts.push_back({"delete-modify", path});
            continue;
        }

        if (!has_o && has_t)
        {
            // HEAD lacks it, the commit has it: the commit added it
            if (!has_b)
            {
                write_file(path, object_of(target_c.files, path));
                merged_index[path] = ht; // take the add
                touched_disk = true;
                continue;
            }
            // the commit modified it and HEAD later deleted the whole file
            write_file(path, object_of(target_c.files, path));
            merged_index[path] = ht; // Version from the commit left in the tree
            conflicts.push_back({"modify-delete", path});
            continue;
        }

        // both sides present with different content: textual three-way
        const string base_text = has_b ? object_of(base_c.files, path) : "";
        const string ours_text = object_of(ours_c.files, path);
        const string theirs_text = object_of(target_c.files, path);
        merging::MergeResult m =
            merging::three_way(base_text, ours_text, theirs_text,
                               "HEAD", short_id);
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
                 << " deleted in " << short_id
                 << " and modified in HEAD. Version HEAD left in the tree."
                 << term::reset() << endl;
        else if (item.first == "modify-delete")
            cout << term::red()
                 << "CONFLICT (modify/delete): " << item.second
                 << " modified in " << short_id
                 << " and deleted in HEAD. Version from " << short_id
                 << " left in the tree."
                 << term::reset() << endl;
    }

    if (!conflicts.empty())
    {
        // the markers stay in the tree and the merged index keeps the
        // resolutions' stage; the same conflicts file a merge writes lets
        // status list the unmerged paths and 'mygit commit' refuse until
        // every path is staged. CHERRY_PICK_HEAD names the state so
        // status can report it and --abort can undo it; the resolution
        // commit is single-parent - a plain 'mygit add' +
        // 'mygit commit -m' finishes the pick, no merge-state files
        ofstream f(conflicts_file.c_str());
        for (const auto &item : conflicts)
            f << item.first << " " << item.second << "\n";
        write_file(cherry_pick_file, target_c.id + "\n");
        save_index(merged_index);
        cout << "Automatic cherry-pick failed; fix conflicts and then commit "
             << "the result." << endl;
        return false;
    }

    if (!touched_disk && merged_index == ours_c.files)
    {
        cout << "Nothing to pick; HEAD already carries " << short_id << "." << endl;
        return false;
    }

    save_index(merged_index);
    // hook-free, like the merge commit: only an explicit 'mygit commit'
    // passes the pre-commit gate. git's provenance trailer, flattened to
    // the single line this commit format holds
    return commit_with_parents(target_c.message +
                                   " (cherry picked from " + short_id + ")",
                               "", false);
}

bool MyGit::cherry_pick_abort()
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return false;
    }
    if (merge_in_progress())
    {
        cerr << "error: a merge is in progress; 'mygit merge --abort' is "
             << "the way out of that one." << endl;
        return false;
    }
    if (!file_exists(cherry_pick_file))
    {
        cerr << "error: no cherry-pick in progress; nothing to abort." << endl;
        return false;
    }

    string pick_id = read_file(cherry_pick_file);
    while (!pick_id.empty() && (pick_id.back() == '\n' || pick_id.back() == '\r'))
        pick_id.pop_back();

    set<string> conflicted;
    for (const auto &item : load_conflicts())
        conflicted.insert(item.second);

    Commit head = load_commit_object(get_head_commit_hash());
    auto index = load_index();
    for (const auto &item : index)
    {
        if (conflicted.count(item.first))
            continue; // conflict markers are expected noise here
        if (!file_exists(item.first) ||
            hash_content(read_file(item.first)) != item.second)
        {
            cerr << "error: cannot abort safely: '" << item.first
                 << "' has changes that are not part of the cherry-pick; "
                 << "commit or restore them first." << endl;
            return false;
        }
    }

    // files the pick brought in leave the disk; HEAD's snapshot returns.
    // restore_tree rewrites the tracked files and resets the index to HEAD
    for (const auto &item : index)
        if (!head.files.count(item.first))
        {
            error_code ec;
            fs::remove(item.first, ec);
        }
    restore_tree(head);

    error_code ec;
    fs::remove(cherry_pick_file, ec);
    fs::remove(conflicts_file, ec);
    cout << "Cherry-pick aborted; back at " << head.id.substr(0, 7) << endl;
    return true;
}
