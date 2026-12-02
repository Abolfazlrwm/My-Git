// Branches, tags and merge. Kept in its own file because the ref plumbing
// (symbolic HEAD, ancestry walks) reads differently from the object-store
// code in MyGit.cpp.
#include "MyGit.hpp"
#include "Merge.hpp"
#include "Term.hpp"

#include <iostream>
#include <fstream>
#include <algorithm>
#include <filesystem>
#include <set>
#include <vector>

#ifdef _WIN32
#include <direct.h>
#define MYGIT_MKDIR(p) _mkdir((p).c_str())
#else
#define MYGIT_MKDIR(p) mkdir((p).c_str(), 0755)
#endif

using namespace std;

namespace fs = std::filesystem;

// git's naming rules, trimmed to the ones that can actually corrupt the
// refs directory layout: path tricks, wildcards, trailing .lock
bool MyGit::valid_ref_name(const string &name)
{
    if (name.empty() || name.size() > 100)
        return false;
    if (name.front() == '-' || name.front() == '.' || name.back() == '.')
        return false;
    if (name == "@" || name == "HEAD")
        return false;
    if (name.size() >= 5 && name.compare(name.size() - 5, 5, ".lock") == 0)
        return false;
    if (name.find("..") != string::npos)
        return false;
    for (char c : name)
    {
        if (c == ' ' || c == '~' || c == '^' || c == ':' || c == '?' ||
            c == '*' || c == '[' || c == '\\' || c == '/' || c < 32)
            return false;
    }
    return true;
}

string MyGit::ref_path(const string &name)
{
    return refs_dir + "/" + name;
}

bool MyGit::branch_exists(const string &name)
{
    return file_exists(ref_path(name));
}

bool MyGit::tag_exists(const string &name)
{
    return file_exists(tags_dir + "/" + name);
}

// content of HEAD between "ref: refs/heads/" and the end; empty = detached
string MyGit::current_branch()
{
    string raw = read_file(head_file);
    raw.erase(remove(raw.begin(), raw.end(), '\r'), raw.end());
    while (!raw.empty() && (raw.back() == '\n' || raw.back() == ' '))
        raw.pop_back();

    const string marker = "ref: refs/heads/";
    if (raw.rfind(marker, 0) == 0)
        return raw.substr(marker.size());
    return "";
}

// resolution order used by checkout and show: branch, then tag, then a
// commit id/prefix. kind tells the caller which one matched.
string MyGit::resolve_target(const string &name, string &kind)
{
    kind.clear();
    if (branch_exists(name))
    {
        kind = "branch";
        return read_file(ref_path(name)); // empty for an unborn branch
    }
    if (tag_exists(name))
    {
        kind = "tag";
        return read_file(tags_dir + "/" + name);
    }
    string commit = resolve_commit(name);
    if (!commit.empty())
    {
        kind = "commit";
        return commit;
    }
    return "";
}

bool MyGit::create_branch(const string &name)
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return false;
    }
    if (!valid_ref_name(name))
    {
        cerr << "error: '" << name << "' is not a valid branch name." << endl;
        return false;
    }
    if (branch_exists(name))
    {
        cerr << "error: a branch named '" << name << "' already exists." << endl;
        return false;
    }
    string head = get_head_commit_hash();
    if (head.empty())
    {
        cerr << "error: cannot create branch '" << name
             << "': no commits yet." << endl;
        return false;
    }
    write_file(ref_path(name), head);
    cout << "Created branch '" << name << "'" << endl;
    return true;
}

bool MyGit::list_branches()
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return false;
    }

    string current = current_branch();
    vector<string> names;
    error_code ec;
    for (const auto &entry : fs::directory_iterator(refs_dir, ec))
        names.push_back(entry.path().filename().string());
    sort(names.begin(), names.end());

    if (names.empty() && current.empty())
    {
        // detached HEAD in an old-format repository
        string h = get_head_commit_hash();
        cout << "* (HEAD detached at " << (h.size() > 7 ? h.substr(0, 7) : h)
             << ")" << endl;
        return true;
    }

    for (const string &name : names)
    {
        if (name == current)
            cout << "* " << term::green() << name << term::reset() << endl;
        else
            cout << "  " << name << endl;
    }
    return true;
}

bool MyGit::delete_branch(const string &name, bool force)
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return false;
    }
    if (!branch_exists(name))
    {
        cerr << "error: branch '" << name << "' not found." << endl;
        return false;
    }
    if (name == current_branch())
    {
        cerr << "error: cannot delete the branch you are on ('" << name
             << "'); switch away first." << endl;
        return false;
    }

    string tip = read_file(ref_path(name));
    if (!force)
    {
        // -d only removes work that is reachable from the current HEAD,
        // so a mistake cannot throw away unreachable commits
        string head = get_head_commit_hash();
        if (head.empty() || !is_ancestor(tip, head))
        {
            cerr << "error: branch '" << name
                 << "' is not fully merged; use -D to force." << endl;
            return false;
        }
    }

    error_code ec;
    fs::remove(ref_path(name), ec);
    cout << "Deleted branch '" << name << "' (was "
         << tip.substr(0, 7) << ")" << endl;
    return true;
}

// walk every parent edge (merge commits carry two) from `from` looking
// for `ancestor`; the visited set keeps diamond histories from looping
bool MyGit::is_ancestor(const string &ancestor, const string &from)
{
    if (ancestor.empty() || from.empty())
        return false;
    set<string> seen;
    vector<string> queue{from};
    for (size_t i = 0; i < queue.size() && seen.size() < 100000; ++i)
    {
        const string current = queue[i];
        if (current == ancestor)
            return true;
        if (!seen.insert(current).second)
            continue;
        Commit c = load_commit_object(current);
        if (c.id.empty())
            continue;
        if (!c.parent_id.empty())
            queue.push_back(c.parent_id);
        if (!c.second_parent_id.empty())
            queue.push_back(c.second_parent_id);
    }
    return false;
}

// the closest commit reachable from both tips: collect everything reachable
// from `a`, then walk from `b` (both parent edges everywhere) and return
// the first commit that is also in a's set. No common commit means the
// histories are unrelated and the caller refuses.
string MyGit::merge_base(const string &a, const string &b)
{
    if (a.empty() || b.empty())
        return "";
    set<string> reach_a;
    vector<string> qa{a};
    for (size_t i = 0; i < qa.size() && reach_a.size() < 100000; ++i)
    {
        if (!reach_a.insert(qa[i]).second)
            continue;
        Commit c = load_commit_object(qa[i]);
        if (c.id.empty())
            continue;
        if (!c.parent_id.empty())
            qa.push_back(c.parent_id);
        if (!c.second_parent_id.empty())
            qa.push_back(c.second_parent_id);
    }

    set<string> seen_b;
    vector<string> qb{b};
    for (size_t i = 0; i < qb.size() && seen_b.size() < 100000; ++i)
    {
        const string current = qb[i];
        if (reach_a.count(current))
            return current;
        if (!seen_b.insert(current).second)
            continue;
        Commit c = load_commit_object(current);
        if (c.id.empty())
            continue;
        if (!c.parent_id.empty())
            qb.push_back(c.parent_id);
        if (!c.second_parent_id.empty())
            qb.push_back(c.second_parent_id);
    }
    return "";
}

// three-way merge. Fast-forward stays what it was: the current branch
// slides up to the target. Diverged histories now merge for real: the
// closest common ancestor is the base, every file is resolved against
// base/ours/theirs, clean results are staged and auto-committed with two
// parents, and touching edits leave conflict markers plus enough state
// ('mygit merge --abort', 'mygit status') to recover either way.
bool MyGit::merge(const string &name)
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return false;
    }
    if (name == "--abort")
        return merge_abort();
    if (!branch_exists(name))
    {
        cerr << "merge: '" << name << "' is not a branch here." << endl;
        return false;
    }
    if (merge_in_progress())
    {
        cerr << "error: a merge is already in progress; resolve it with "
             << "'mygit add', or back out with 'mygit merge --abort'." << endl;
        return false;
    }

    string head = get_head_commit_hash();
    if (head.empty())
    {
        cerr << "merge: the current branch has no commits; nothing to merge into." << endl;
        return false;
    }

    string target = read_file(ref_path(name));
    if (target == head)
    {
        cout << "Already up to date." << endl;
        return true;
    }
    if (is_ancestor(target, head))
    {
        cout << "Already up to date. (" << name << " is behind)" << endl;
        return true;
    }
    // nothing below moves files on a no-op, but a real merge must not
    // stomp unstaged work - the guard both paths share
    if (working_tree_dirty())
    {
        cerr << "error: cannot merge: your working tree has unstaged changes; "
             << "commit or 'mygit restore' them first" << endl;
        return false;
    }
    if (is_ancestor(head, target))
    {
        // moving to the tip of <name> is a pure ff: the tree rewrite is
        // the same code path checkout uses, then the ref moves
        Commit tip = load_commit_object(target);
        restore_tree(tip);
        update_head(target);
        cout << "Fast-forward" << endl;
        cout << "  " << head.substr(0, 7) << " -> " << term::yellow()
             << target.substr(0, 7) << term::reset()
             << " (" << name << ")" << endl;
        return true;
    }

    const string base = merge_base(head, target);
    if (base.empty())
    {
        cerr << "error: refusing to merge unrelated histories "
             << "(no common ancestor)." << endl;
        return false;
    }

    const Commit base_c = load_commit_object(base);
    const Commit ours_c = load_commit_object(head);
    const Commit theirs_c = load_commit_object(target);

    // every path any of the three snapshots mentions
    set<string> paths;
    for (const auto &tree : {base_c.files, ours_c.files, theirs_c.files})
        for (const auto &item : tree)
            paths.insert(item.first);

    auto object_of = [&](const map<string, string> &tree, const string &path)
    {
        return read_file(objects_dir + "/" + tree.at(path));
    };

    map<string, string> merged_index;
    vector<pair<string, string>> conflicts; // kind, path
    vector<string> auto_merged;

    for (const string &path : paths)
    {
        const bool has_b = base_c.files.count(path) > 0;
        const bool has_o = ours_c.files.count(path) > 0;
        const bool has_t = theirs_c.files.count(path) > 0;
        const string hb = has_b ? base_c.files.at(path) : "";
        const string ho = has_o ? ours_c.files.at(path) : "";
        const string ht = has_t ? theirs_c.files.at(path) : "";

        if (!has_o && !has_t)
            continue; // both sides deleted it
        if (has_o && has_t && ho == ht)
        {
            merged_index[path] = ho; // same content on both sides
            continue;
        }

        if (has_o && !has_t)
        {
            if (!has_b)
            {
                merged_index[path] = ho; // ours added it, theirs never had it
                continue;
            }
            if (hb == ho)
            {
                // theirs deleted what we never touched: apply the deletion
                error_code ec;
                fs::remove(path, ec);
                continue;
            }
            // we edited, they deleted: keep our version on disk
            merged_index[path] = ho;
            conflicts.push_back({"delete-modify", path});
            continue;
        }
        if (!has_o && has_t)
        {
            if (!has_b)
            {
                write_file(path, object_of(theirs_c.files, path));
                merged_index[path] = ht; // theirs added it
                continue;
            }
            if (hb == ht)
            {
                // we deleted what they never touched: stay deleted
                continue;
            }
            // they edited, we deleted: leave their version in the tree
            write_file(path, object_of(theirs_c.files, path));
            merged_index[path] = ht;
            conflicts.push_back({"modify-delete", path});
            continue;
        }

        // both sides present with different content
        const string base_text = has_b ? object_of(base_c.files, path) : "";
        const string ours_text = object_of(ours_c.files, path);
        const string theirs_text = object_of(theirs_c.files, path);
        merging::MergeResult m =
            merging::three_way(base_text, ours_text, theirs_text, "HEAD", name);
        write_file(path, m.text);
        const string merged_hash = hash_content(m.text);
        write_file(objects_dir + "/" + merged_hash, m.text);
        merged_index[path] = merged_hash;
        if (m.clean)
            auto_merged.push_back(path);
        else
            conflicts.push_back({"content", path});
    }

    // git prints the informational lines before the verdict
    for (const string &path : auto_merged)
        cout << "Auto-merging " << path << endl;
    for (const auto &item : conflicts)
    {
        if (item.first == "content")
            cout << term::red() << "CONFLICT (content): Merge conflict in "
                 << item.second << term::reset() << endl;
        else if (item.first == "modify-delete")
            cout << term::red()
                 << "CONFLICT (modify/delete): " << item.second
                 << " deleted in HEAD and modified in " << name
                 << ". Version " << name << " left in the tree."
                 << term::reset() << endl;
        else
            cout << term::red()
                 << "CONFLICT (modify/delete): " << item.second
                 << " modified in HEAD and deleted in " << name
                 << ". Version HEAD left in the tree."
                 << term::reset() << endl;
    }

    save_index(merged_index);

    if (!conflicts.empty())
    {
        // leave enough state to finish or back out
        write_file(merge_head_file, target);
        ofstream f(conflicts_file.c_str());
        for (const auto &item : conflicts)
            f << item.first << " " << item.second << "\n";
        cout << "Automatic merge failed; fix conflicts and then commit the result." << endl;
        return false;
    }

    cout << "Merge made by the three-way merge." << endl;
    // hook-free, like git: 'git merge' auto-commits without running
    // pre-commit; only an explicit 'mygit commit' passes through the gate
    return commit_with_parents("Merge branch '" + name + "'", target, false);
}

// back out of a conflicted merge: restore the pre-merge tree, clear the
// state. Work unrelated to the merge is protected - the abort refuses
// rather than quietly discarding it.
bool MyGit::merge_abort()
{
    if (!merge_in_progress())
    {
        cerr << "error: no merge in progress; nothing to abort." << endl;
        return false;
    }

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
                 << "' has changes that are not part of the merge; "
                 << "commit or restore them first." << endl;
            return false;
        }
    }

    // files the merge brought in leave the disk; HEAD's snapshot returns
    for (const auto &item : index)
        if (!head.files.count(item.first))
        {
            error_code ec;
            fs::remove(item.first, ec);
        }
    restore_tree(head);

    error_code ec;
    fs::remove(merge_head_file, ec);
    fs::remove(conflicts_file, ec);
    cout << "Merge aborted; back at " << head.id.substr(0, 7) << endl;
    return true;
}

bool MyGit::create_tag(const string &name, const string &hash)
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return false;
    }
    if (!valid_ref_name(name))
    {
        cerr << "error: '" << name << "' is not a valid tag name." << endl;
        return false;
    }
    if (tag_exists(name))
    {
        cerr << "error: tag '" << name << "' already exists." << endl;
        return false;
    }

    string resolved = hash.empty() ? get_head_commit_hash() : resolve_commit(hash);
    if (resolved.empty())
    {
        cerr << "error: commit '" << (hash.empty() ? "HEAD" : hash)
             << "' not found." << endl;
        return false;
    }
    write_file(tags_dir + "/" + name, resolved);
    cout << "Created tag '" << name << "' at " << resolved.substr(0, 7) << endl;
    return true;
}

bool MyGit::delete_tag(const string &name)
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return false;
    }
    if (!tag_exists(name))
    {
        cerr << "error: tag '" << name << "' not found." << endl;
        return false;
    }

    string tip = read_file(tags_dir + "/" + name);
    error_code ec;
    fs::remove(tags_dir + "/" + name, ec);
    cout << "Deleted tag '" << name << "' (was "
         << (tip.size() > 7 ? tip.substr(0, 7) : tip) << ")" << endl;
    return true;
}

// 'checkout -b <name>': the working tree is left untouched (the new branch
// starts at the same snapshot), so unlike checkout this carries unstaged
// edits over instead of refusing them - the same trade git makes.
bool MyGit::checkout_new_branch(const string &name)
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return false;
    }
    if (!valid_ref_name(name))
    {
        cerr << "error: '" << name << "' is not a valid branch name." << endl;
        return false;
    }
    if (branch_exists(name))
    {
        cerr << "error: a branch named '" << name << "' already exists." << endl;
        return false;
    }

    string head = get_head_commit_hash();
    if (!head.empty())
        write_file(ref_path(name), head);
    // an unborn HEAD just re-points the symbolic ref; the first commit
    // lands on the new branch, same as git
    write_file(head_file, "ref: refs/heads/" + name);
    cout << "Switched to a new branch '" << name << "'" << endl;
    return true;
}

bool MyGit::list_tags()
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return false;
    }

    vector<string> names;
    error_code ec;
    for (const auto &entry : fs::directory_iterator(tags_dir, ec))
        names.push_back(entry.path().filename().string());
    sort(names.begin(), names.end());

    if (names.empty())
    {
        cout << "No tags yet." << endl;
        return true;
    }
    for (const string &name : names)
    {
        string h = read_file(tags_dir + "/" + name);
        cout << name << " " << h.substr(0, 7) << endl;
    }
    return true;
}
