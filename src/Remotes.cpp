// Local remotes (issue #11): repositories talking to each other over
// filesystem paths. No network transport, no packing - objects travel
// as loose files exactly like 'clone' moves them, which keeps the
// zero-dependency promise. push moves this history out (fast-forward
// only), fetch brings the remote's history in and records its branch
// tips under refs/remotes/<name>/<branch>, pull is fetch plus the
// three-way merge. The table lives in .mygit/remotes as name<TAB>path
// lines, written and read only here.
#include "MyGit.hpp"
#include "Term.hpp"

#include <iostream>
#include <fstream>
#include <algorithm>
#include <filesystem>
#include <set>
#include <vector>

using namespace std;

namespace fs = std::filesystem;

namespace
{

// ref files carry a trailing newline; every comparison wants the bare id
string trim_ref(string s)
{
    s.erase(remove(s.begin(), s.end(), '\r'), s.end());
    while (!s.empty() && (s.back() == '\n' || s.back() == ' '))
        s.pop_back();
    return s;
}

// another repository's index. Same two formats as ours (see
// MyGit.cpp): a "mygit-index 2" marker line opens the hash-first format
// whose paths may hold spaces; files without the marker are the old
// path-first layout and read with the last-token-is-hash rule
map<string, string> load_index_at(const string &repo_root)
{
    map<string, string> idx;
    ifstream f((repo_root + "/.mygit/index").c_str());
    vector<string> lines;
    string line;
    while (getline(f, line))
        lines.push_back(line);

    size_t start = 0;
    bool v2 = !lines.empty() && lines[0] == index_format_marker;
    if (v2)
        start = 1;
    for (size_t i = start; i < lines.size(); ++i)
    {
        const string &row = lines[i];
        if (row.empty())
            continue;
        auto entry = v2 ? parse_hash_first(row) : parse_hash_last(row);
        if (!entry)
            continue; // another store's stray line: skip, not ours to fix
        idx[entry->first] = entry->second;
    }
    return idx;
}

} // namespace

// the <TAB> separator keeps paths with spaces readable (the index cannot
// hold such paths yet, but a remote can point anywhere); a line without
// a tab, or an empty one, is skipped rather than trusted
vector<pair<string, string>> MyGit::load_remotes()
{
    vector<pair<string, string>> out;
    ifstream f(remotes_file.c_str());
    string line;
    while (getline(f, line))
    {
        line.erase(remove(line.begin(), line.end(), '\r'), line.end());
        const size_t tab = line.find('\t');
        if (tab == string::npos || tab == 0 || tab + 1 == line.size())
            continue;
        out.push_back({line.substr(0, tab), line.substr(tab + 1)});
    }
    return out;
}

string MyGit::remote_path_for(const string &name)
{
    for (const auto &item : load_remotes())
        if (item.first == name)
            return item.second;
    return "";
}

// the branch a remote checkout currently has out, read from its HEAD;
// empty when the remote is detached or unborn
string MyGit::remote_head_branch(const string &path)
{
    const string marker = "ref: refs/heads/";
    string raw = trim_ref(read_file(path + "/" + head_file));
    if (raw.rfind(marker, 0) == 0)
        return raw.substr(marker.size());
    return "";
}

// shared front matter for push/fetch/pull: the remote must be configured
// and the path it names must still hold a repository (a deleted checkout
// should fail here, not halfway through an object copy)
bool MyGit::remote_ready(const string &name, string &path)
{
    path = remote_path_for(name);
    if (path.empty())
    {
        cerr << "error: no remote named '" << name << "'; "
             << "'mygit remote -v' lists the configured ones." << endl;
        return false;
    }
    if (!fs::is_directory(fs::path(path) / root_dir))
    {
        cerr << "fatal: remote '" << name << "' points at '" << path
             << "', which is not a MyGit repository (no .mygit/ inside)."
             << endl;
        return false;
    }
    return true;
}

// ---- the config commands -----------------------------------------------

bool MyGit::remote_list(bool verbose)
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return false;
    }
    const auto remotes = load_remotes();
    if (remotes.empty())
    {
        cout << "no remotes configured; add one with "
             << "'mygit remote add <name> <path>'." << endl;
        return true;
    }
    for (const auto &item : remotes)
    {
        if (verbose)
            cout << item.first << "\t" << item.second << endl;
        else
            cout << item.first << endl;
    }
    return true;
}

bool MyGit::remote_add(const string &name, const string &path)
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return false;
    }
    if (!valid_ref_name(name))
    {
        cerr << "error: '" << name << "' is not a valid remote name." << endl;
        return false;
    }
    if (!remote_path_for(name).empty())
    {
        cerr << "error: a remote named '" << name << "' already exists." << endl;
        return false;
    }
    // validate now: a remote that is not a repository would fail later
    // anyway, and fail far less clearly
    if (!fs::is_directory(fs::path(path) / root_dir))
    {
        cerr << "fatal: '" << path
             << "' is not a MyGit repository (no .mygit/ inside)." << endl;
        return false;
    }
    ofstream f(remotes_file.c_str(), ios::app);
    f << name << "\t" << path << "\n";
    return true;
}

bool MyGit::remote_remove(const string &name)
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return false;
    }
    const auto remotes = load_remotes();
    bool found = false;
    ofstream f(remotes_file.c_str(), ios::trunc);
    for (const auto &item : remotes)
    {
        if (item.first == name)
        {
            found = true;
            continue;
        }
        f << item.first << "\t" << item.second << "\n";
    }
    if (!found)
    {
        // the rewrite above kept the table byte-identical
        cerr << "error: no remote named '" << name << "'." << endl;
        return false;
    }
    // the tracking refs belonged to this remote alone
    error_code ec;
    fs::remove_all(remote_refs_dir + "/" + name, ec);
    return true;
}

// ---- the transport ------------------------------------------------------

// walk a history from tip, newest first, stopping wherever the other
// store already holds the commit: pushing re-sends only what the remote
// lacks, fetching only copies what this store lacks. Merge commits walk
// both parent lines; the visited set keeps diamonds from duplicating
vector<string> MyGit::missing_history(
    const string &tip,
    const function<bool(const string &)> &have,
    const function<Commit(const string &)> &load)
{
    vector<string> out;
    set<string> seen;
    vector<string> queue{tip};
    for (size_t i = 0; i < queue.size() && seen.size() < 100000; ++i)
    {
        const string &id = queue[i];
        if (!seen.insert(id).second)
            continue;
        if (have(id) && id != tip)
            continue; // the other side has it, so its ancestors too
        out.push_back(id);
        const Commit c = load(id);
        if (c.id.empty())
            continue;
        if (!c.parent_id.empty())
            queue.push_back(c.parent_id);
        if (!c.second_parent_id.empty())
            queue.push_back(c.second_parent_id);
    }
    return out;
}

// read a commit record out of another repository's store
Commit MyGit::load_commit_at(const string &repo_root, const string &hash)
{
    ifstream f((repo_root + "/" + commits_dir + "/" + hash).c_str());
    if (!f)
        return Commit();
    return parse_commit_record(f, hash, [&](const string &candidate)
                               { return file_exists(repo_root + "/" + objects_dir + "/" + candidate); });
}

// copy one commit record plus every object its tree references from this
// store into another repository's store
bool MyGit::copy_commit_to(const string &repo_root, const string &hash)
{
    const Commit c = load_commit_object(hash);
    if (c.id.empty())
        return false;
    write_file(repo_root + "/" + commits_dir + "/" + hash,
               read_file(commits_dir + "/" + hash));
    for (const auto &item : c.files)
    {
        const string dst = repo_root + "/" + objects_dir + "/" + item.second;
        if (file_exists(dst))
            continue;
        const string src = objects_dir + "/" + item.second;
        if (!file_exists(src))
        {
            cerr << "fatal: object '" << item.second
                 << "' is missing from the store; the repository is corrupt."
                 << endl;
            return false;
        }
        write_file(dst, read_file(src));
    }
    return true;
}

// the mirror: one commit record plus its objects, remote -> here
bool MyGit::copy_commit_from(const string &repo_root, const string &hash)
{
    const Commit c = load_commit_at(repo_root, hash);
    if (c.id.empty())
        return false;
    const string src = repo_root + "/" + commits_dir + "/" + hash;
    if (!file_exists(src))
    {
        cerr << "fatal: commit record '" << hash
             << "' is missing from the remote's store." << endl;
        return false;
    }
    write_file(commits_dir + "/" + hash, read_file(src));
    for (const auto &item : c.files)
    {
        const string dst = objects_dir + "/" + item.second;
        if (file_exists(dst))
            continue;
        const string obj = repo_root + "/" + objects_dir + "/" + item.second;
        if (!file_exists(obj))
        {
            cerr << "fatal: object '" << item.second
                 << "' is missing from the remote's store." << endl;
            return false;
        }
        write_file(dst, read_file(obj));
    }
    return true;
}

// move a branch or tag out. The ref on the remote moves last, after the
// objects it needs have landed - a push that dies halfway leaves the
// remote's old tip intact, never a ref pointing at nothing
bool MyGit::push(const string &remote, const string &name, bool force)
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return false;
    }
    string path;
    if (!remote_ready(remote, path))
        return false;

    // what moves: an explicit branch or tag, else the current branch
    const string ref_name = name.empty() ? current_branch() : name;
    string kind;
    string tip;
    if (branch_exists(ref_name))
    {
        kind = "branch";
        tip = trim_ref(read_file(ref_path(ref_name)));
    }
    else if (tag_exists(ref_name))
    {
        kind = "tag";
        tip = trim_ref(read_file(tags_dir + "/" + ref_name));
    }
    else
    {
        cerr << "error: '" << ref_name << "' is not a branch or tag here."
             << endl;
        return false;
    }
    if (tip.empty())
    {
        cerr << "error: '" << ref_name
             << "' has no commits yet; nothing to push." << endl;
        return false;
    }

    const string remote_ref = kind == "branch"
        ? path + "/" + refs_dir + "/" + ref_name
        : path + "/" + tags_dir + "/" + ref_name;
    const string theirs = trim_ref(read_file(remote_ref));
    if (!theirs.empty() && theirs == tip)
    {
        cout << "Everything up-to-date" << endl;
        return true;
    }

    const bool theirs_known = file_exists(commits_dir + "/" + theirs);
    if (kind == "branch")
    {
        // fast-forward only: the remote tip must be an ancestor of what
        // we push. Verifying that needs the remote's commit in this
        // store; when it is missing, fetch is the honest way forward
        if (!theirs.empty())
        {
            if (!theirs_known)
            {
                if (!force)
                {
                    cerr << "error: the remote has commits you do not have;"
                         << endl
                         << "fetch first ('mygit fetch " << remote
                         << "'), then push again," << endl
                         << "or push --force to overwrite the remote ref."
                         << endl;
                    return false;
                }
            }
            else if (!is_ancestor(theirs, tip) && !force)
            {
                cerr << "error: pushing would lose the remote's commits"
                     << endl
                     << "  (its tip " << theirs.substr(0, 7)
                     << " is not an ancestor of " << tip.substr(0, 7) << ");"
                     << endl
                     << "fetch and merge first, or push --force to overwrite."
                     << endl;
                return false;
            }
        }
    }
    else if (!theirs.empty() && theirs != tip && !force)
    {
        // tags are immutable by convention: a different target under the
        // same name needs --force, stated just like the branch case
        cerr << "error: the remote already has tag '" << ref_name << "' at "
             << theirs.substr(0, 7) << ";" << endl
             << "push --force to move it to " << tip.substr(0, 7) << "."
             << endl;
        return false;
    }

    // updating the branch the remote currently has checked out would
    // leave its index and working tree stale (git refuses this by
    // default). The local-remote equivalent of receive.denyCurrentBranch=
    // updateInstead: the checkout must be clean, and then it is synced
    // to the pushed tree, so nothing on that side goes stale. The guard
    // runs before any object moves, so a refused push leaves no junk
    const bool checked_out =
        kind == "branch" && remote_head_branch(path) == ref_name;
    map<string, string> their_index;
    const Commit new_tip = load_commit_object(tip);
    if (checked_out)
    {
        their_index = load_index_at(path);
        const map<string, string> their_tree =
            theirs.empty() ? map<string, string>() : load_commit_at(path, theirs).files;
        if (their_index != their_tree)
        {
            cerr << "error: refusing to update the remote's checked-out branch '"
                 << ref_name << "': its index does not match its HEAD."
                 << endl
                 << "commit or restore there first, or push to another branch."
                 << endl;
            return false;
        }
        // every tracked path the push touches must be unedited on disk,
        // or the sync would discard someone's uncommitted work
        set<string> touched;
        for (const auto &item : their_index)
            touched.insert(item.first);
        for (const auto &item : new_tip.files)
            touched.insert(item.first);
        for (const string &p : touched)
        {
            if (!their_index.count(p))
                continue; // untracked on the remote: none of our business
            const string disk = read_file(path + "/" + p);
            if (!file_exists(path + "/" + p) ||
                hash_content(disk) != their_index.at(p))
            {
                cerr << "error: refusing to update the remote's checked-out branch '"
                     << ref_name << "': '" << p
                     << "' has uncommitted edits there." << endl
                     << "commit or restore them first, or push to another branch."
                     << endl;
                return false;
            }
        }
    }

    // copy the missing history, tip first
    auto have = [&](const string &h)
    { return file_exists(path + "/" + commits_dir + "/" + h); };
    auto load = [&](const string &h) { return load_commit_object(h); };
    int copied = 0;
    for (const string &h : missing_history(tip, have, load))
        if (copy_commit_to(path, h))
            ++copied;
    if (copied > 0)
        cout << "Writing objects: " << copied << " new commit(s) + their file objects"
             << endl;

    write_file(remote_ref, tip);

    if (checked_out)
    {
        // the remote checkout follows its branch: the pushed tree lands
        // on its disk, files the tree dropped leave it, and its index
        // matches the new HEAD exactly like 'mygit checkout' would leave
        // this repository's
        for (const auto &item : their_index)
            if (!new_tip.files.count(item.first))
            {
                error_code ec;
                fs::remove(path + "/" + item.first, ec);
            }
        for (const auto &item : new_tip.files)
            write_file(path + "/" + item.first,
                       read_file(path + "/" + objects_dir + "/" + item.second));
        // the remote's index in the format 2 layout, so its own reads see
        // every pushed path - spaces included
        ofstream f((path + "/" + index_file).c_str());
        f << index_format_marker << "\n";
        for (const auto &item : new_tip.files)
            f << item.second << " " << item.first << "\n";
    }

    cout << "To " << path << endl;
    if (theirs.empty())
        cout << " * [new " << (kind == "branch" ? "branch" : "tag") << "]      "
             << tip.substr(0, 7) << " -> " << ref_name << endl;
    else if (theirs_known && is_ancestor(theirs, tip))
        cout << "   " << theirs.substr(0, 7) << ".." << tip.substr(0, 7)
             << "  " << ref_name << " -> " << ref_name << endl;
    else
        cout << " + " << theirs.substr(0, 7) << "..." << tip.substr(0, 7)
             << " " << ref_name << " -> " << ref_name
             << " (forced update)" << endl;
    return true;
}

// copy the remote's objects in and record its branch tips under
// refs/remotes/<name>/<branch>. The working tree and the local branches
// are never touched; an empty name fetches every configured remote
bool MyGit::fetch(const string &remote)
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return false;
    }

    vector<string> names;
    if (remote.empty())
    {
        for (const auto &item : load_remotes())
            names.push_back(item.first);
        if (names.empty())
        {
            cerr << "error: no remotes configured; add one with "
                 << "'mygit remote add <name> <path>'." << endl;
            return false;
        }
    }
    else
        names.push_back(remote);

    bool ok = true;
    for (const string &name : names)
    {
        string path;
        if (!remote_ready(name, path))
        {
            ok = false;
            continue;
        }

        // the remote's branches, sorted for deterministic output
        vector<string> branches;
        error_code ec;
        const fs::path heads = fs::path(path) / refs_dir;
        for (const auto &entry : fs::directory_iterator(heads, ec))
            branches.push_back(entry.path().filename().string());
        sort(branches.begin(), branches.end());
        if (ec)
        {
            cerr << "fatal: cannot read the remote's refs: " << ec.message()
                 << endl;
            ok = false;
            continue;
        }

        auto have = [&](const string &h)
        { return file_exists(commits_dir + "/" + h); };
        auto load = [&](const string &h)
        { return load_commit_at(path, h); };

        vector<string> lines;
        for (const string &branch : branches)
        {
            const string tip =
                trim_ref(read_file(path + "/" + refs_dir + "/" + branch));
            if (tip.empty())
                continue;
            const string track = remote_refs_dir + "/" + name + "/" + branch;
            const string old = trim_ref(read_file(track));
            if (old == tip)
                continue; // nothing moved for this branch
            bool copied_ok = true;
            for (const string &h : missing_history(tip, have, load))
                if (!copy_commit_from(path, h))
                {
                    copied_ok = false;
                    break;
                }
            if (!copied_ok)
            {
                ok = false;
                continue; // the tracking ref stays at the last good tip
            }
            write_file(track, tip);
            if (old.empty())
                lines.push_back(" * [new branch]      " + tip.substr(0, 7) +
                                "     " + branch + " -> " + name + "/" + branch);
            else
                lines.push_back("   " + old.substr(0, 7) + ".." +
                                tip.substr(0, 7) + "     " + branch + " -> " +
                                name + "/" + branch);
        }

        // git prints nothing for a remote that had nothing to give:
        // the report only appears when a branch actually moved
        if (!lines.empty())
        {
            cout << "From " << path << endl;
            for (const string &line : lines)
                cout << line << endl;
        }
    }
    return ok;
}

// fetch, then merge the remote branch into HEAD through the same
// three-way engine 'mygit merge' uses: a fetch fast-forwards a branch
// that is behind, diverged histories auto-merge, and touching edits
// surface as conflicts resolvable through the established flow
bool MyGit::pull(const string &remote, const string &branch)
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return false;
    }
    string path;
    if (!remote_ready(remote, path))
        return false;

    // pull is fetch plus a merge, never less: even an up-to-date pull
    // refreshes the tracking refs
    if (!fetch(remote))
        return false;

    // which remote branch? explicit argument, else the remote's HEAD
    const string ref = branch.empty() ? remote_head_branch(path) : branch;
    if (ref.empty())
    {
        cerr << "error: cannot tell which branch to pull; the remote's HEAD"
             << " is detached." << endl
             << "pass one: 'mygit pull " << remote << " <branch>'." << endl;
        return false;
    }

    const string tip =
        trim_ref(read_file(remote_refs_dir + "/" + remote + "/" + ref));
    if (tip.empty())
    {
        cerr << "error: the remote has no branch '" << ref << "'." << endl;
        return false;
    }

    return merge_commit(tip, remote + "/" + ref, "remote");
}
