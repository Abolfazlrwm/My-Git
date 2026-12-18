// Branches, tags and merge. Kept in its own file because the ref plumbing
// (symbolic HEAD, ancestry walks) reads differently from the object-store
// code in MyGit.cpp.
#include "MyGit.hpp"
#include "Storage.hpp"
#include "Merge.hpp"
#include "Renames.hpp"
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
    return valid_ref_name(name) && file_exists(ref_path(name));
}

bool MyGit::tag_exists(const string &name)
{
    return valid_ref_name(name) && file_exists(tags_dir + "/" + name);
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

// resolution order used by checkout, show, blame, cherry-pick, revert,
// diff and (since v1.16) merge: branch, then tag, then a remote-tracking
// ref, then a commit id/prefix. kind tells the caller which one matched.
// The first two namespaces can never collide with the third:
// valid_ref_name rejects '/' outright, so a branch or tag named
// origin/master is unrepresentable and a slash-containing name can only
// ever match this layer.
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
    // remote-tracking refs: origin/master names
    // .mygit/refs/remotes/origin/master. Branch, tag and remote names all
    // pass valid_ref_name, which rejects '/' outright, so a tracking ref
    // is always exactly one <remote>/<branch> pair - the first '/' splits
    // it, and anything else here falls through to commit-id resolution.
    if (name.find('/') != string::npos)
    {
        const size_t pos = name.find('/');
        const string remote = name.substr(0, pos);
        const string branch = name.substr(pos + 1);
        const string path = remote_refs_dir + "/" + remote + "/" + branch;
        if (valid_ref_name(remote) && valid_ref_name(branch) && file_exists(path))
        {
            kind = "remote";
            // ref files carry a trailing newline; every comparison wants
            // the bare id - same trim current_branch() applies
            string tip = read_file(path);
            tip.erase(remove(tip.begin(), tip.end(), '\r'), tip.end());
            while (!tip.empty() && (tip.back() == '\n' || tip.back() == ' '))
                tip.pop_back();
            return tip;
        }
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
    storage::replace(ref_path(name), head);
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
// Since v1.16 the target is anything resolve_target accepts: a branch,
// a tag, a remote-tracking ref (origin/master), or a commit id/prefix.
bool MyGit::merge(const string &name)
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return false;
    }
    if (name == "--abort")
        return merge_abort();

    string kind;
    string resolved = resolve_target(name, kind);
    if (resolved.empty())
    {
        cerr << "merge: '" << name << "' is not a branch, a tag, a "
             << "remote-tracking ref or a commit here." << endl;
        return false;
    }
    // the machinery below is shared with 'pull': pull fetches a remote
    // and merges its tip through the exact same path. The label names the
    // target in output and conflict markers; the kind shapes the
    // auto-commit message. A commit id speaks for itself in full, the
    // way git prints `Merge commit '<sha>'` rather than the prefix typed.
    string label = name;
    if (kind == "commit")
        label = resolved;
    return merge_commit(resolved, label, kind);
}

// the merge machinery, parameterized on the target commit, the label
// that names it in output and conflict markers, and the ref kind that
// shapes the auto-commit message: a branch says "Merge branch", a
// remote-tracking ref "Merge remote-tracking branch" (pull's phrasing),
// a tag "Merge tag", a bare commit "Merge commit"
bool MyGit::merge_commit(const string &target, const string &label,
                         const string &kind)
{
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

    if (target == head)
    {
        cout << "Already up to date." << endl;
        return true;
    }
    if (is_ancestor(target, head))
    {
        cout << "Already up to date. (" << label << " is behind)" << endl;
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
    const Commit ours_c = load_commit_object(head);
    const Commit theirs_c = load_commit_object(target);
    if (load_index() != ours_c.files || !load_conflicts().empty() || file_exists(cherry_pick_file))
    {
        cerr << "error: merge would discard staged changes or an unresolved operation; "
             << "commit or finish it first." << endl;
        return false;
    }
    storage::check_destinations(".", ours_c.files, theirs_c.files);
    if (is_ancestor(head, target))
    {
        // moving to the tip of <label> is a pure ff: the tree rewrite is
        // the same code path checkout uses, then the ref moves
        restore_tree(theirs_c);
        update_head(target);
        cout << "Fast-forward" << endl;
        cout << "  " << head.substr(0, 7) << " -> " << term::yellow()
             << target.substr(0, 7) << term::reset()
             << " (" << label << ")" << endl;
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

    // every path any of the three snapshots mentions
    set<string> paths;
    for (const auto &tree : {base_c.files, ours_c.files, theirs_c.files})
        for (const auto &item : tree)
            paths.insert(item.first);

    auto object_of = [&](const map<string, string> &tree, const string &path)
    {
        return read_file(objects_dir + "/" + tree.at(path));
    };

    // ---- rename detection -------------------------------------------
    // A rename shows up as "old path vanished, new path appeared" on one
    // side. Each side is checked on its own: the base paths that side
    // deleted pair against the paths that side added. Only candidate
    // contents are materialized, so a merge with no renames costs nothing
    // beyond two set walks.
    auto detect_side = [&](const map<string, string> &base_files,
                           const map<string, string> &side_files)
    {
        vector<pair<string, string>> removed, added;
        for (const auto &item : base_files)
            if (!side_files.count(item.first))
                removed.push_back({item.first, object_of(base_files, item.first)});
        for (const auto &item : side_files)
            if (!base_files.count(item.first))
                added.push_back({item.first, object_of(side_files, item.first)});
        return renaming::detect(removed, added);
    };

    map<string, string> renamed_ours;   // old path -> new path, per side
    map<string, string> renamed_theirs;
    // a pairing is only valid when the other side does not carry BOTH
    // names itself: if they kept the old path and also hold the new one,
    // the new name is their own independent add, and merging through the
    // rename would silently swallow their copy - that case falls back to
    // the plain per-path handling below. When they renamed the old path
    // away (both sides landing on one new name included), the pair is the
    // honest read and the merge follows it.
    for (const renaming::Pair &p :
         detect_side(base_c.files, ours_c.files))
        if (!(theirs_c.files.count(p.from) && theirs_c.files.count(p.to)))
            renamed_ours[p.from] = p.to;
    for (const renaming::Pair &p :
         detect_side(base_c.files, theirs_c.files))
        if (!(ours_c.files.count(p.from) && ours_c.files.count(p.to)))
            renamed_theirs[p.from] = p.to;

    // every path the rename logic consumes: the old names and their targets
    set<string> consumed;
    for (const auto &item : renamed_ours)
    {
        consumed.insert(item.first);
        consumed.insert(item.second);
    }
    for (const auto &item : renamed_theirs)
    {
        consumed.insert(item.first);
        consumed.insert(item.second);
    }

    map<string, string> merged_index;
    vector<pair<string, string>> conflicts; // kind, path
    vector<string> auto_merged;

    // ---- resolve the renamed files ----------------------------------
    // renamed_olds is a sorted set, so the output stays deterministic
    set<string> renamed_olds;
    for (const auto &item : renamed_ours)
        renamed_olds.insert(item.first);
    for (const auto &item : renamed_theirs)
        renamed_olds.insert(item.first);

    for (const string &old_path : renamed_olds)
    {
        const bool by_ours = renamed_ours.count(old_path) > 0;
        const bool by_theirs = renamed_theirs.count(old_path) > 0;
        const string base_text = object_of(base_c.files, old_path);

        if (by_ours && by_theirs)
        {
            const string &qo = renamed_ours.at(old_path);
            const string &qt = renamed_theirs.at(old_path);
            if (qo == qt)
            {
                // both sides landed on the same new name: one file, its
                // edits merge against the old path's base content
                const string ours_text = object_of(ours_c.files, qo);
                const string theirs_text = object_of(theirs_c.files, qt);
                if (ours_text == theirs_text)
                {
                    merged_index[qo] = ours_c.files.at(qo); // identical edits
                    continue;
                }
                merging::MergeResult m = merging::three_way(
                    base_text, ours_text, theirs_text, "HEAD", label);
                write_file(qo, m.text);
                const string mh = hash_content(m.text);
                write_file(objects_dir + "/" + mh, m.text);
                merged_index[qo] = mh;
                if (m.clean)
                    auto_merged.push_back(qo);
                else
                    conflicts.push_back({"content", qo});
            }
            else
            {
                // rename/rename: two names, no honest way to pick one -
                // both versions stay in the tree and in the index, so
                // 'status' lists them and an abort knows to remove the
                // one that is not HEAD's
                write_file(qt, object_of(theirs_c.files, qt));
                merged_index[qo] = ours_c.files.at(qo);
                merged_index[qt] = theirs_c.files.at(qt);
                conflicts.push_back({"rename-rename", qo});
                conflicts.push_back({"rename-rename", qt});
                cout << term::red()
                     << "CONFLICT (rename/rename): " << old_path
                     << " renamed to " << qo << " in HEAD and " << qt
                     << " in " << label << " respectively."
                     << " Both versions left in the tree."
                     << term::reset() << endl;
            }
            continue;
        }

        if (by_ours)
        {
            const string &q = renamed_ours.at(old_path);
            if (theirs_c.files.count(old_path))
            {
                const string theirs_text = object_of(theirs_c.files, old_path);
                if (theirs_text == base_text)
                {
                    // they never touched it: the rename stands silently
                    merged_index[q] = ours_c.files.at(q);
                    continue;
                }
                // they edited the old path, we moved the file: their edit
                // follows the rename and merges into the new name
                const string ours_text = object_of(ours_c.files, q);
                merging::MergeResult m = merging::three_way(
                    base_text, ours_text, theirs_text, "HEAD", label);
                write_file(q, m.text);
                const string mh = hash_content(m.text);
                write_file(objects_dir + "/" + mh, m.text);
                merged_index[q] = mh;
                if (m.clean)
                    auto_merged.push_back(q);
                else
                    conflicts.push_back({"content", q});
            }
            else
            {
                // they deleted the old path while we renamed it: keep our
                // renamed file and let the user decide
                merged_index[q] = ours_c.files.at(q);
                conflicts.push_back({"rename-delete", q});
                cout << term::red()
                     << "CONFLICT (rename/delete): " << old_path
                     << " renamed to " << q << " in HEAD, but deleted in "
                     << label << ". Version HEAD left in the tree at " << q
                     << "." << term::reset() << endl;
            }
            continue;
        }

        // theirs renamed, ours did not
        const string &q = renamed_theirs.at(old_path);
        if (ours_c.files.count(old_path))
        {
            const string ours_text = object_of(ours_c.files, old_path);
            const string theirs_text = object_of(theirs_c.files, q);
            if (ours_text == base_text)
            {
                // we never touched it: take their rename silently, the old
                // name leaves the tree
                write_file(q, theirs_text);
                error_code ec;
                fs::remove(old_path, ec);
                merged_index[q] = theirs_c.files.at(q);
                continue;
            }
            // we edited the old path, they moved the file: our edit merges
            // into the new name
            merging::MergeResult m = merging::three_way(
                base_text, ours_text, theirs_text, "HEAD", label);
            write_file(q, m.text);
            error_code ec;
            fs::remove(old_path, ec);
            const string mh = hash_content(m.text);
            write_file(objects_dir + "/" + mh, m.text);
            merged_index[q] = mh;
            if (m.clean)
                auto_merged.push_back(q);
            else
                conflicts.push_back({"content", q});
        }
        else
        {
            // we deleted the old path while they renamed it: their renamed
            // file lands in the tree and the user decides
            const string theirs_text = object_of(theirs_c.files, q);
            write_file(q, theirs_text);
            merged_index[q] = theirs_c.files.at(q);
            conflicts.push_back({"delete-rename", q});
            cout << term::red()
                 << "CONFLICT (rename/delete): " << old_path
                 << " renamed to " << q << " in " << label
                 << ", but deleted in HEAD. Version " << label
                 << " left in the tree at " << q << "."
                 << term::reset() << endl;
        }
    }

    for (const string &path : paths)
    {
        if (consumed.count(path))
            continue; // already resolved through its rename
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
            merging::three_way(base_text, ours_text, theirs_text, "HEAD", label);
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
        // rename kinds printed their CONFLICT lines where the old and new
        // names were both at hand; the kinds below are all that remain
        if (item.first == "content")
            cout << term::red() << "CONFLICT (content): Merge conflict in "
                 << item.second << term::reset() << endl;
        else if (item.first == "modify-delete")
            cout << term::red()
                 << "CONFLICT (modify/delete): " << item.second
                 << " deleted in HEAD and modified in " << label
                 << ". Version " << label << " left in the tree."
                 << term::reset() << endl;
        else if (item.first == "delete-modify")
            cout << term::red()
                 << "CONFLICT (modify/delete): " << item.second
                 << " modified in HEAD and deleted in " << label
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
    string verb = "branch";
    if (kind == "remote")
        verb = "remote-tracking branch";
    else if (kind == "tag")
        verb = "tag";
    else if (kind == "commit")
        verb = "commit";
    return commit_with_parents("Merge " + verb + " '" + label + "'", target, false);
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
    storage::replace(tags_dir + "/" + name, resolved);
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
        storage::replace(ref_path(name), head);
    // an unborn HEAD just re-points the symbolic ref; the first commit
    // lands on the new branch, same as git
    storage::replace(head_file, "ref: refs/heads/" + name);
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
