// Stash: park the tracked working tree and get it back later. Each entry
// is a real commit object whose parent is HEAD at save time and whose
// tree is the working tree snapshot; the stack of ids lives in
// .mygit/stash, newest first. Stash commits are unreachable from HEAD,
// so log never shows them. Pop/apply reuses the three-way merge engine:
// base is the parent snapshot, ours is the current working tree, theirs
// is the parked tree - so a pop onto a diverged tree auto-merges the same
// way a branch merge does, and touching edits conflict honestly.
#include "MyGit.hpp"
#include "Merge.hpp"
#include "Term.hpp"

#include <iostream>
#include <fstream>
#include <sstream>
#include <set>
#include <algorithm>
#include <filesystem>

using namespace std;

namespace fs = std::filesystem;

vector<string> MyGit::load_stash()
{
    vector<string> out;
    ifstream f(stash_file.c_str());
    string id;
    while (f >> id)
        if (id.size() == 64)
            out.push_back(id);
    return out;
}

void MyGit::save_stash(const vector<string> &entries)
{
    ofstream f(stash_file.c_str());
    for (const string &id : entries)
        f << id << "\n";
}

// 'mygit stash': snapshot every tracked path's working tree content (a
// missing file parks a deletion), stack it, then reset to HEAD. Both
// staged and unstaged edits park together - one snapshot, not git's two
// commits - and popped changes come back unstaged; that trade is stated
// plainly in the README instead of being hidden.
bool MyGit::stash()
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return false;
    }
    if (merge_in_progress())
    {
        cerr << "error: a merge is in progress; resolve it with 'mygit add', "
             << "or back out with 'mygit merge --abort'." << endl;
        return false;
    }

    const auto index = load_index();
    Commit head = load_commit_object(get_head_commit_hash());
    if (head.id.empty() && index.empty())
    {
        cout << "No local changes to save." << endl;
        return true;
    }

    map<string, string> snapshot; // path -> working tree content hash
    bool changed = false;
    for (auto const &item : index)
    {
        if (!file_exists(item.first))
        {
            changed = true; // tracked file deleted: the snapshot omits it
            continue;
        }
        const string content = read_file(item.first);
        const string h = hash_content(content);
        if (h != item.second)
            changed = true; // unstaged edit on disk
        snapshot[item.first] = h;
        if (!file_exists(objects_dir + "/" + h))
            write_file(objects_dir + "/" + h, content);
    }
    if (!changed && index == head.files)
    {
        cout << "No local changes to save." << endl;
        return true;
    }

    // same id recipe as commit_with_parents: an empty second parent keeps
    // the format byte-identical to a normal commit
    const string branch = current_branch();
    const string label = branch.empty() ? "detached HEAD" : branch;
    stringstream msg;
    msg << "WIP on " << label << ": " << head.id.substr(0, 7) << " "
        << head.message;

    Commit c;
    c.parent_id = head.id;
    c.message = msg.str();
    c.timestamp = get_current_time();
    c.files = snapshot;
    stringstream idsrc;
    idsrc << c.parent_id << c.second_parent_id << c.message << c.timestamp;
    for (auto const &item : c.files)
        idsrc << item.first << item.second;
    c.id = hash_content(idsrc.str());
    save_commit_object(c);

    vector<string> entries = load_stash();
    entries.insert(entries.begin(), c.id);
    save_stash(entries);

    cout << "Saved working directory and index state " << msg.str() << endl;

    // back to HEAD: paths the index knew but HEAD never did leave the
    // disk (staged new files), then restore_tree rewrites HEAD's content
    // and resets the index
    for (auto const &item : index)
        if (!head.files.count(item.first))
        {
            error_code ec;
            fs::remove(item.first, ec);
        }
    restore_tree(head);
    return true;
}

bool MyGit::stash_list()
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return false;
    }

    const vector<string> entries = load_stash();
    for (size_t i = 0; i < entries.size(); ++i)
    {
        const Commit c = load_commit_object(entries[i]);
        cout << "stash@{" << i << "}: "
             << (c.message.empty() ? entries[i] : c.message) << endl;
    }
    return true;
}

bool MyGit::stash_drop()
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return false;
    }

    vector<string> entries = load_stash();
    if (entries.empty())
    {
        cerr << "error: No stash entries found." << endl;
        return false;
    }
    const string dropped = entries.front();
    entries.erase(entries.begin());
    save_stash(entries);
    cout << "Dropped stash@{0} (" << dropped.substr(0, 7) << ")" << endl;
    return true;
}

// 'stash pop' / 'stash apply'. Nothing is written before the safety
// pre-check passes, so a refused pop leaves the tree and the stash stack
// exactly as they were.
bool MyGit::stash_pop(bool drop_after)
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return false;
    }
    if (merge_in_progress())
    {
        cerr << "error: a merge is in progress; resolve it with 'mygit add', "
             << "or back out with 'mygit merge --abort'." << endl;
        return false;
    }

    vector<string> entries = load_stash();
    if (entries.empty())
    {
        cerr << "error: No stash entries found." << endl;
        return false;
    }
    const string id = entries.front();
    const Commit stash = load_commit_object(id);
    if (stash.id.empty())
    {
        cerr << "error: stash@{0} (" << id.substr(0, 7)
             << ") points at a missing commit; 'mygit stash drop' clears it." << endl;
        return false;
    }
    // the base is the snapshot's parent, not HEAD: popping onto an
    // unborn branch or after more commits works the same way
    const Commit base = load_commit_object(stash.parent_id);
    const auto index = load_index();

    // every path the stash actually changed relative to its base
    set<string> consider;
    for (auto const &item : stash.files)
        if (!base.files.count(item.first) || base.files.at(item.first) != item.second)
            consider.insert(item.first);
    for (auto const &item : base.files)
        if (!stash.files.count(item.first))
            consider.insert(item.first);

    // an untracked file where the stash wants to write would be lost;
    // refuse the whole pop upfront instead of half-applying
    for (const string &path : consider)
    {
        if (index.count(path) || !file_exists(path))
            continue;
        const string existing = hash_content(read_file(path));
        if (!stash.files.count(path) || existing != stash.files.at(path))
        {
            cerr << "error: would be overwritten by pop: '" << path
                 << "' is untracked here; move or remove it first." << endl;
            return false;
        }
    }

    vector<string> conflicts;
    int applied = 0;

    for (const string &path : consider)
    {
        const bool has_b = base.files.count(path) > 0;
        const bool has_s = stash.files.count(path) > 0;
        const string base_hash = has_b ? base.files.at(path) : "";
        const string stash_hash = has_s ? stash.files.at(path) : "";
        const bool tracked_now = index.count(path) > 0;
        const bool exists = file_exists(path);
        const bool has_o = tracked_now && exists;
        const string ours_content = has_o ? read_file(path) : "";
        const string ours_hash = has_o ? hash_content(ours_content) : "";
        // a tracked path whose file vanished reads as a local deletion;
        // an untracked leftover only got this far if it matches the stash
        const bool ours_deleted = tracked_now && !exists;
        const bool ours_untracked = !tracked_now && exists;

        // an untracked file already carrying the stash content: applied
        if (ours_untracked)
            continue;
        // the stash version is already on disk
        if (has_o && has_s && ours_hash == stash_hash)
            continue;

        if (ours_deleted && !has_s)
        {
            ++applied; // both sides deleted it: stays deleted
            continue;
        }

        const bool ours_unchanged =
            (has_o && has_b && ours_hash == base_hash) || (!has_o && !has_b);
        if (ours_unchanged)
        {
            // ours never moved since the stash: take the stash version
            // wholesale
            if (has_s)
                write_file(path, read_file(objects_dir + "/" + stash_hash));
            else
            {
                error_code ec;
                fs::remove(path, ec);
            }
            ++applied;
            continue;
        }

        if (ours_deleted)
        {
            // we deleted a file the base tracked and the stash edited
            write_file(path, read_file(objects_dir + "/" + stash_hash));
            cout << term::red()
                 << "CONFLICT (modify/delete): " << path
                 << " was deleted here but changed in the stash; "
                 << "the stash version is in the tree." << term::reset()
                 << endl;
            conflicts.push_back(path);
            continue;
        }

        // both sides moved: three-way merge, git's own stash-pop labels
        const string base_text = has_b ? read_file(objects_dir + "/" + base_hash) : "";
        const string stash_text = has_s ? read_file(objects_dir + "/" + stash_hash) : "";
        merging::MergeResult m = merging::three_way(
            base_text, ours_content, stash_text,
            "Updated upstream", "Stashed changes");
        write_file(path, m.text);
        if (m.clean)
        {
            cout << "Auto-merging " << path << endl;
            ++applied;
        }
        else
        {
            cout << term::red() << "CONFLICT (content): Merge conflict in "
                 << path << term::reset() << endl;
            conflicts.push_back(path);
        }
    }

    if (!conflicts.empty())
    {
        cout << "The stash entry is kept in case you need it again." << endl;
        return false;
    }

    if (applied == 0)
        cout << "Already up to date." << endl;

    if (drop_after)
    {
        entries.erase(entries.begin());
        save_stash(entries);
        cout << "Dropped stash@{0} (" << id.substr(0, 7) << ")" << endl;
    }
    else
        cout << "Applied stash@{0} (" << id.substr(0, 7) << ")" << endl;
    return true;
}
