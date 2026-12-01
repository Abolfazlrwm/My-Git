// Branches, tags and merge. Kept in its own file because the ref plumbing
// (symbolic HEAD, ancestry walks) reads differently from the object-store
// code in MyGit.cpp.
#include "MyGit.hpp"
#include "Term.hpp"

#include <iostream>
#include <fstream>
#include <algorithm>
#include <filesystem>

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

// walk the parent chain from `from` down to `ancestor`; depth-capped so a
// corrupted repository cannot spin the process forever
bool MyGit::is_ancestor(const string &ancestor, const string &from, int depth)
{
    if (depth > 100000 || ancestor.empty() || from.empty())
        return false;
    string current = from;
    while (!current.empty())
    {
        if (current == ancestor)
            return true;
        Commit c = load_commit_object(current);
        if (c.id.empty())
            return false;
        current = c.parent_id;
        ++depth;
        if (depth > 100000)
            return false;
    }
    return false;
}

// fast-forward only: the current branch simply slides up to the target.
// Diverged histories are refused loudly instead of inventing merge commits
// the object model cannot represent yet.
bool MyGit::merge(const string &name)
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return false;
    }
    if (!branch_exists(name))
    {
        cerr << "merge: '" << name << "' is not a branch here." << endl;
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
    if (!is_ancestor(head, target))
    {
        cerr << "merge: histories diverged; only fast-forward merges are "
             << "supported right now." << endl;
        return false;
    }

    // moving to the tip of <name> is a pure ff: the tree rewrite is the
    // same code path checkout uses, then the ref moves
    Commit tip = load_commit_object(target);
    restore_tree(tip);
    update_head(target);
    cout << "Fast-forward" << endl;
    cout << "  " << head.substr(0, 7) << " -> " << term::yellow()
         << target.substr(0, 7) << term::reset()
         << " (" << name << ")" << endl;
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
