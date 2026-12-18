#include "MyGit.hpp"
#include "Storage.hpp"
#include "SHA256.hpp"
#include "Diff.hpp"
#include "Merge.hpp"
#include "Term.hpp"
#include "version.hpp"
#include <iomanip>
#include <iostream>
#include <fstream>
#include <sstream>
#include <cstdio>
#include <ctime>
#include <chrono>
#include <set>
#include <sys/stat.h>
#include <optional>
#ifndef _WIN32
#include <sys/wait.h> // WIFEXITED / WEXITSTATUS for hook exit codes
#endif
#include <filesystem>
#include <algorithm>

#ifdef _WIN32
#include <direct.h>
#define MYGIT_MKDIR(p) _mkdir((p).c_str())
#else
#define MYGIT_MKDIR(p) mkdir((p).c_str(), 0755)
#endif

using namespace std;

namespace
{
bool trackable(const string& name)
{
    const std::filesystem::path path(name);
    if (name.empty() || path.has_root_path() || name.find('\0') != string::npos)
        return false;
    for (const auto& component : path)
    {
        string part = component.string();
        if (part == "..")
            return false;
        // These directories hold control data, never tracked user files.
        for (auto& c : part)
            if (c >= 'A' && c <= 'Z')
                c = static_cast<char>(c - 'A' + 'a');
        if (part == ".mygit" || part == ".git")
            return false;
    }
    return true;
}
}

MyGit::MyGit() {}

bool MyGit::directory_exists(const string &path)
{
    struct stat info;
    return stat(path.c_str(), &info) == 0 && (info.st_mode & S_IFDIR);
}

bool MyGit::file_exists(const string &path)
{
    struct stat info;
    return stat(path.c_str(), &info) == 0 && (info.st_mode & S_IFREG);
}

bool MyGit::repo_exists()
{
    return directory_exists(root_dir);
}

// direct mkdir() call instead of shelling out, so we don't leave a stray
// "nul" file behind on Linux (that redirect was a Windows-only habit)
// mkdir() only creates the last component, so walk the path level by level
void MyGit::create_dir(const string &path)
{
    string built;
    stringstream ss(path);
    string part;
    while (getline(ss, part, '/'))
    {
        if (part.empty())
            continue;
        built = built.empty() ? part : built + "/" + part;
        MYGIT_MKDIR(built); // existing levels just fail silently, that is fine
    }
}

bool MyGit::init()
{
    if (directory_exists(root_dir))
    {
        cout << "Error: Repository already exists." << endl;
        return false;
    }
    // mkdir() does not create parents, so the root must come first
    create_dir(root_dir);
    create_dir(objects_dir);
    create_dir(commits_dir);
    create_dir(refs_dir);
    create_dir(tags_dir);
    // hooks are empty until the user drops executable scripts in here
    create_dir(hooks_dir);
    // HEAD points at a branch name, not a commit id, so commits land on
    // refs/heads/<branch> and switching branches never rewrites history
    storage::replace(head_file, "ref: refs/heads/master");
    cout << "Initialized empty MyGit repository in .mygit/" << endl;
    return true;
}

// local clone (issue #8): copy an existing repository's store and
// materialize the working tree of its HEAD. The store is copied verbatim
// - objects, commits, branches, tags, HEAD - so history and ids survive
// byte for byte, including objects no ref points at (small repos, no
// packfiles). Runtime state stays behind on purpose: a mid-merge source
// stays mid-merge there, the clone starts with no stash stack, no remote
// table (remotes are per-checkpoint config, like hooks), an empty hooks
// dir and a fresh index, matching what git carries over.
bool MyGit::clone_repo(const string &src, const string &dst)
{
    namespace fs = std::filesystem;

    const fs::path src_path(src);
    if (!fs::is_directory(src_path / root_dir))
    {
        cerr << "fatal: repository '" << src
             << "' does not exist (no .mygit/ inside)" << endl;
        return false;
    }

    // git's default: the destination is the source's basename
    fs::path dst_path = dst.empty() ? src_path.filename() : fs::path(dst);
    if (dst_path.empty() || dst_path == ".")
    {
        cerr << "fatal: could not infer a destination name; pass one: "
             << "mygit clone <src> <dst>" << endl;
        return false;
    }

    error_code ec;
    if (fs::exists(dst_path, ec) && !fs::is_empty(dst_path, ec))
    {
        cerr << "fatal: destination path '" << dst_path.string()
             << "' already exists and is not an empty directory." << endl;
        return false;
    }

    cout << "Cloning into '" << dst_path.string() << "'..." << endl;

    const auto store = fs::weakly_canonical(src_path / root_dir);
    const auto relative = fs::weakly_canonical(dst_path).lexically_relative(store);
    if (!relative.empty() && *relative.begin() != "..")
        throw runtime_error("clone destination must be outside the source store");
    fs::create_directories(dst_path / root_dir);
    // Copy history by allowlist. Unknown local settings, locks, hooks and
    // pending operations never arrive in the new checkout, even briefly.
    for (const auto& dir : {objects_dir, commits_dir, refs_dir, remote_refs_dir, tags_dir})
    {
        const auto source = src_path / dir;
        const auto dest = dst_path / dir;
        fs::create_directories(dest);
        if (fs::is_directory(fs::symlink_status(source)))
            fs::copy(source, dest, fs::copy_options::recursive | fs::copy_options::skip_symlinks);
        else if (fs::exists(fs::symlink_status(source)))
            throw runtime_error("invalid store directory: " + source.string());
    }
    if (!fs::is_regular_file(fs::symlink_status(src_path / head_file)))
        throw runtime_error("missing or invalid HEAD");
    fs::copy_file(src_path / head_file, dst_path / head_file);
    fs::create_directory(dst_path / hooks_dir);
    fs::current_path(dst_path);
    Commit head = load_commit_object(get_head_commit_hash());
    storage::check_destinations(".", {}, head.files);
    for (const auto& item : head.files)
        write_file(item.first, storage::read(fs::path(objects_dir) / item.second));
    save_index(head.files);

    cout << "done." << endl;
    return true;
}

bool MyGit::add(const string &filename)
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return false;
    }

    // '-A' and '--all' are aliases for '.', like git
    if (filename == "-A" || filename == "--all")
        return add(".");

    // every on-disk format is line-based, so a path holding a line break
    // could never round-trip; refusing here beats corrupting the index
    if (filename.find('\n') != string::npos || filename.find('\r') != string::npos)
    {
        cerr << "error: '" << filename
             << "': paths with line breaks cannot be tracked." << endl;
        return false;
    }

    if (!trackable(filename))
        throw runtime_error("expected a path inside the working tree");

    // one stat decides both questions: is it there, and is it a directory
    struct stat info;
    if (stat(filename.c_str(), &info) != 0)
    {
        cerr << "Error: File '" << filename << "' not found." << endl;
        return false;
    }
    if (std::filesystem::is_symlink(std::filesystem::symlink_status(filename)))
        throw runtime_error("not a regular file or directory: " + filename);
    if (info.st_mode & S_IFDIR)
    {
        // a directory argument stages every regular file under it. Paths
        // land in the index relative to the repository root with '/'
        // separators - the same spelling status, commits and checkout use
        // on every platform. Ignored files are skipped quietly, like git's
        // bulk adds; the store is never walked into, at any depth, so a
        // nested repository's .mygit cannot leak into the index either.
        namespace fs = std::filesystem;
        error_code ec;
        set<string> candidates;
        for (auto it = fs::recursive_directory_iterator(fs::path(filename), fs::directory_options::skip_permission_denied, ec);
             it != fs::recursive_directory_iterator(); it.increment(ec))
        {
            if (ec)
                break;
            fs::path p = it->path();
            if (it->is_directory(ec))
            {
                if (!trackable(p.string()))
                    it.disable_recursion_pending(); // the store, never staged
                continue;
            }
            string path = p.string();
            // strip the "./" or ".\" prefix a root walk starts with, then
            // fold separators to the '/' the index is written in
            if (path.rfind("./", 0) == 0 || path.rfind(".\\", 0) == 0)
                path = path.substr(2);
            std::replace(path.begin(), path.end(), '\\', '/');
            if (!trackable(path) || !it->is_regular_file() || it->is_symlink() || is_ignored(path))
                continue;
            candidates.insert(path); // sorted, so the output is deterministic
        }
        if (candidates.empty())
        {
            cerr << "error: '" << filename << "' holds nothing to stage - the"
                 << " directory is empty or every file matches .mygitignore."
                 << endl;
            return false;
        }
        auto index = load_index();
        for (const string &path : candidates)
        {
            if (!stage_file(path, index))
                return false;
        }
        save_index(index);
        return true;
    }

    if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(filename)))
        throw runtime_error("not a regular file: " + filename);

    if (is_ignored(filename))
    {
        cout << "Skipping '" << filename << "': matched by .mygitignore" << endl;
        return true;
    }

    // the single-file path keeps the exact operation order the tool has
    // always used - reordering load/save around the file read measurably
    // slowed re-adding a large unchanged tree (see docs/BENCHMARKS.md)
    string content = storage::read(filename);

    string file_hash = hash_content(content);
    write_file(objects_dir + "/" + file_hash, content);

    auto index = load_index();
    index[filename] = file_hash;
    save_index(index);
    // staging a conflicted path is how a merge conflict gets resolved
    resolve_conflict(filename);
    cout << "Staged file: " << filename << endl;
    return true;
}

// one file into the object store and the caller's index snapshot. The
// directory walk of add() funnels through here: it loads the index once,
// stages every candidate, and saves once - a bulk add pays the index
// read/write a single time instead of once per file
bool MyGit::stage_file(const string &path, map<string, string> &index)
{
    // directory walks can surface paths with line breaks on POSIX; the
    // line-based formats cannot hold them, so they refuse instead of
    // silently mis-parsing later
    if (path.find('\n') != string::npos || path.find('\r') != string::npos)
    {
        cerr << "error: '" << path
             << "': paths with line breaks cannot be tracked." << endl;
        return false;
    }
    string content = storage::read(path);
    string file_hash = hash_content(content);
    write_file(objects_dir + "/" + file_hash, content);
    index[path] = file_hash;
    // staging a conflicted path is how a merge conflict gets resolved
    resolve_conflict(path);
    cout << "Staged file: " << path << endl;
    return true;
}

bool MyGit::commit(const string &message)
{
    return commit_with_parents(message, "");
}

// run a hook from .mygit/hooks. Missing hook: nothing to do. pre-commit
// exits nonzero -> the commit is refused (its own output is what the user
// sees, exactly like git). On POSIX an existing but non-executable hook
// also refuses the commit, matching git's "cannot run" error. Windows
// runs hooks through sh like Git for Windows does - the same POSIX
// scripts work there; 9009 is cmd.exe's "command not found", meaning no
// sh on PATH, and that refuses the commit instead of failing silently.
bool MyGit::run_hook(const string &name)
{
    const string path = hooks_dir + "/" + name;
    if (!file_exists(path))
        return true;

#ifdef _WIN32
    int rc = system(("sh \"" + path + "\"").c_str());
    if (rc == 9009)
    {
        cerr << "error: cannot run " << path
             << " (no 'sh' on PATH); install Git for Windows or remove it."
             << endl;
        return false;
    }
    return rc == 0;
#else
    struct stat info;
    if (stat(path.c_str(), &info) != 0 || !(info.st_mode & S_IXUSR))
    {
        cerr << "error: cannot run " << path
             << " (not executable); 'chmod +x' it or remove it." << endl;
        return false;
    }

    int rc = system(path.c_str());
    return WIFEXITED(rc) && WEXITSTATUS(rc) == 0;
#endif
}

bool MyGit::commit_with_parents(const string &message, const string &explicit_second,
                                bool run_hooks)
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return false;
    }

    const bool concluding = merge_in_progress();
    auto index = load_index();
    Commit head = load_commit_object(get_head_commit_hash());
    if (index.empty() && head.id.empty())
    {
        cout << "Nothing to commit (staging area empty)." << endl;
        return false;
    }

    // a merge commit records the resolution itself, so the usual
    // "index matches HEAD" refusal does not apply mid-merge
    if (!concluding && explicit_second.empty() && !head.id.empty() &&
        index == head.files)
    {
        cout << "Nothing to commit (staging area matches last commit)." << endl;
        return false;
    }

    string second_parent = explicit_second;
    if (second_parent.empty() && concluding)
        second_parent = read_file(merge_head_file);
    while (!second_parent.empty() &&
           (second_parent.back() == '\n' || second_parent.back() == '\r'))
        second_parent.pop_back();

    // unresolved conflicts block the commit whichever flow produced them:
    // a merge (tracked by MERGE_HEAD) or a conflicted revert (no merge
    // state, only the conflicts file)
    if (!load_conflicts().empty())
    {
        cerr << "error: unresolved conflicts remain; 'mygit status' lists them - "
             << "resolve each file, 'mygit add' it, then commit." << endl;
        return false;
    }

    // last gate before the snapshot lands: a nonzero pre-commit veto
    // stops the commit without any state having been written
    if (run_hooks && !run_hook("pre-commit"))
        return false;

    Commit c;
    c.parent_id = head.id;
    c.second_parent_id = second_parent;
    c.message = message;
    c.timestamp = get_current_time();
    c.files = index;

    // the id covers both parents, the message, the microsecond timestamp
    // and the exact content being committed, so identical snapshots
    // collapse to one id; with an empty second parent the input matches
    // the pre-merge format byte for byte, keeping old ids stable
    c.id = c.compute_id();

    // sum up the byte size of every object going into this snapshot
    size_t total_bytes = 0;
    for (auto const &item : c.files)
        total_bytes += storage::read(objects_dir + "/" + item.second).size();

    save_commit_object(c);
    update_head(c.id);

    if (concluding)
    {
        error_code ec;
        std::filesystem::remove(merge_head_file, ec);
        std::filesystem::remove(conflicts_file, ec);
    }
    // a resolved cherry-pick concludes with a single-parent 'commit -m'
    // (no merge state involved); its marker has said its piece and leaves
    // with the resolution commit. A clean pick never creates the file, so
    // this is a no-op on that path
    if (file_exists(cherry_pick_file))
    {
        error_code ec;
        std::filesystem::remove(cherry_pick_file, ec);
    }

    // attached HEAD names the branch; detached says so, like git does
    string branch = current_branch();
    cout << "[" << (branch.empty() ? "detached HEAD" : branch) << " "
         << term::yellow() << c.id.substr(0, 7) << term::reset() << "] "
         << c.message << " - " << c.files.size() << " file"
         << (c.files.size() == 1 ? "" : "s")
         << ", " << total_bytes << " bytes" << endl;

    // fire-and-forget: a failing post-commit must not fail the commit
    if (run_hooks)
        run_hook("post-commit");
    return true;
}

bool MyGit::log(bool oneline, long limit, const string &start)
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return false;
    }

    // the walk starts at HEAD, or at whatever the caller names: a branch,
    // a tag, a remote-tracking ref or a commit id - everything
    // resolve_target accepts. An empty repository without a named ref
    // stays the friendly "No commits found." case
    string start_hash;
    if (start.empty())
        start_hash = get_head_commit_hash();
    else
    {
        string kind;
        start_hash = resolve_target(start, kind);
        // remote-tracking ref files carry a trailing newline; branches
        // and tags are written bare, but the trim costs nothing
        start_hash.erase(remove(start_hash.begin(), start_hash.end(), '\r'),
                         start_hash.end());
        while (!start_hash.empty() &&
               (start_hash.back() == '\n' || start_hash.back() == ' '))
            start_hash.pop_back();
    }
    if (start_hash.empty())
    {
        if (start.empty())
            cout << "No commits found." << endl;
        else
            cerr << "fatal: bad revision '" << start
                 << "' - name a branch, a tag or a commit id here." << endl;
        return false;
    }

    // walk both parents of every merge commit, report each commit once,
    // newest first (ISO timestamps sort as strings; ids break ties)
    vector<Commit> chain;
    set<string> seen;
    vector<string> queue{start_hash};
    for (size_t i = 0; i < queue.size() && seen.size() < 100000; ++i)
    {
        Commit c = load_commit_object(queue[i]);
        if (c.id.empty() || !seen.insert(c.id).second)
            continue;
        chain.push_back(c);
        if (!c.parent_id.empty())
            queue.push_back(c.parent_id);
        if (!c.second_parent_id.empty())
            queue.push_back(c.second_parent_id);
    }
    sort(chain.begin(), chain.end(), [](const Commit &a, const Commit &b)
         { return a.timestamp != b.timestamp ? a.timestamp > b.timestamp
                                             : a.id < b.id; });

    // a positive limit caps the printout after the sort, so it is always
    // the newest N commits of the walked history
    long shown = 0;
    for (const Commit &c : chain)
    {
        if (limit > 0 && shown >= limit)
            break;
        ++shown;
        if (oneline)
        {
            cout << "* " << term::yellow() << c.id.substr(0, 7) << term::reset()
                 << " " << c.message << endl;
        }
        else
        {
            cout << "Commit:  " << term::yellow() << c.id << term::reset() << endl;
            if (!c.second_parent_id.empty())
                cout << "Merge:   " << c.parent_id.substr(0, 7) << " "
                     << c.second_parent_id.substr(0, 7) << endl;
            cout << "Date:    " << c.timestamp << endl;
            cout << "Message: " << c.message << endl;
            cout << "-----------------------------------" << endl;
        }
    }
    return true;
}

bool MyGit::checkout(const string &target)
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return false;
    }

    // switching branches mid-merge would leave MERGE_HEAD pointing across
    // branches; finishing or aborting first keeps the state coherent
    if (merge_in_progress())
    {
        cerr << "error: a merge is in progress; conclude it ('mygit commit') "
             << "or back out ('mygit merge --abort') before switching branches"
             << endl;
        return false;
    }

    if (working_tree_dirty())
    {
        cerr << "error: your working tree has unstaged changes; "
             << "commit or 'mygit restore' them first" << endl;
        return false;
    }

    string kind;
    string resolved = resolve_target(target, kind);
    if (kind.empty())
    {
        cerr << "error: '" << target << "' is not a branch, a tag, a "
             << "remote-tracking ref or a commit here." << endl;
        return false;
    }

    Commit c = load_commit_object(resolved);
    const auto head = load_commit_object(get_head_commit_hash());
    if (load_index() != head.files || !load_conflicts().empty() || file_exists(cherry_pick_file))
    {
        cerr << "error: checkout would discard staged changes or an unresolved operation; "
             << "commit or finish it first." << endl;
        return false;
    }
    storage::check_destinations(".", head.files, c.files);
    restore_tree(c);

    if (kind == "branch")
    {
        // HEAD keeps pointing at the ref; commits will land on the branch
        storage::replace(head_file, "ref: refs/heads/" + target);
        cout << "Switched to branch '" << target << "'" << endl;
    }
    else
    {
        // a tag, remote-tracking ref or commit id leaves the branch: HEAD
        // holds the id itself (detached), so the current branch stays
        // where it was
        storage::replace(head_file, resolved);
        cout << "HEAD is now at " << resolved.substr(0, 7)
             << " (" << c.files.size() << " file"
             << (c.files.size() == 1 ? "" : "s") << " restored)";
        if (kind == "tag")
            cout << ", tag: " << target;
        else if (kind == "remote")
            cout << ", remote-tracking ref: " << target;
        cout << endl;
    }
    return true;
}

void MyGit::restore_tree(const Commit &target)
{
    // Do not delete old files before discovering that the target snapshot
    // cannot be restored. Hash each unique blob once during preflight.
    set<string> checked;
    for (const auto& item : target.files)
    {
        if (!checked.insert(item.second).second)
            continue;
        ifstream blob(std::filesystem::path(objects_dir) / item.second, ios::binary);
        if (!blob || hashing::sha256_hex(blob) != item.second)
            throw runtime_error("missing or damaged object: " + item.second);
    }
    // files tracked now but absent from the target snapshot get removed,
    // otherwise checkout would leave stale leftovers behind
    Commit head = load_commit_object(get_head_commit_hash());
    for (auto const &item : head.files)
        if (!target.files.count(item.first))
            std::filesystem::remove(item.first);

    for (auto const &item : target.files)
    {
        string content = storage::read(objects_dir + "/" + item.second);
        write_file(item.first, content);
    }
    save_index(target.files);
}

// exact match first, then a unique prefix match against commit ids
string MyGit::resolve_commit(const string &prefix)
{
    if (prefix == "HEAD")
        return get_head_commit_hash();

    if (prefix.empty() || prefix.size() > 64 || prefix.find_first_not_of("0123456789abcdef") != string::npos)
        return "";
    if (file_exists(commits_dir + "/" + prefix))
        return prefix;

    namespace fs = std::filesystem;
    error_code ec;
    string match;
    for (const auto &entry : fs::directory_iterator(commits_dir, ec))
    {
        string name = entry.path().filename().string();
        if (name.rfind(prefix, 0) == 0)
        {
            if (!match.empty())
                return ""; // ambiguous prefix
            match = name;
        }
    }
    return match;
}

// object names are content hashes; the pipeline lives in SHA256.{hpp,cpp}
// (FNV-1a from v1.1 was replaced in v1.2 - see docs/INTERNALS.md)
string MyGit::hash_content(const string &content)
{
    return hashing::sha256_hex(content);
}

string MyGit::get_current_time()
{
    // ISO-8601 with microseconds, locale independent and naturally sorted.
    // ctime() resolved to whole seconds, which let two commits that share
    // parent, message and tree land on one id inside the same second;
    // the finer clock closes that window (issue #6).
    using namespace std::chrono;
    const auto now_us = duration_cast<microseconds>(system_clock::now().time_since_epoch()).count();
    const time_t secs = static_cast<time_t>(now_us / 1000000);
    // unsigned keeps the %u conversion range explicit: the value is always < 1e6
    const unsigned sub = static_cast<unsigned>(now_us % 1000000);

    tm tmv;
#ifdef _WIN32
    localtime_s(&tmv, &secs);
#else
    localtime_r(&secs, &tmv);
#endif

    // 96 bytes: the theoretical worst case gcc warns about (83 bytes) fits
    char buf[96];
    snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d:%02d.%06u",
             tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday,
             tmv.tm_hour, tmv.tm_min, tmv.tm_sec, sub);
    return buf;
}

string MyGit::read_file(const string &path)
{
    ifstream f(path.c_str(), ios::binary);
    stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

void MyGit::write_file(const string &path, const string &content)
{
    storage::write(path, content);
}

// one "hash path" line as written since 1.17: the hash is a fixed 64
// hex character field followed by one space, the path is everything
// after it - spaces included, which is the whole point of the format
optional<pair<string, string>> parse_hash_first(const string &line)
{
    if (line.size() < 66 || line[64] != ' ' ||
        !looks_like_commit_id(line.substr(0, 64)))
        return nullopt;
    return make_pair(line.substr(65), line.substr(0, 64));
}

// one "path hash" line as written before 1.17: the hash is the last
// token, the path is everything before it. Paths with spaces never fit
// this shape, but the reader recovers them anyway, which is kinder than
// the old >> split that turned "my notes.txt" into a broken entry
optional<pair<string, string>> parse_hash_last(const string &line)
{
    const size_t sp = line.rfind(' ');
    if (sp == string::npos || sp == 0 || sp + 1 >= line.size())
        return nullopt;
    const string hash = line.substr(sp + 1);
    if (!looks_like_commit_id(hash))
        return nullopt;
    return make_pair(line.substr(0, sp), hash);
}

// one file->hash pair from a commit record, old (path first) or new
// (hash first, since 1.17). The hash is always exactly 64 lowercase hex
// characters, so the shape usually decides; a path that is itself
// hash-shaped makes both readings fit, and then object existence breaks
// the tie - a real hash names an object that exists, a file named like
// a hash does not
optional<pair<string, string>> parse_hash_path_line(
    const string &line, const function<bool(const string &)> &object_exists)
{
    const auto first = parse_hash_first(line);
    const auto last = parse_hash_last(line);
    if (first && !last)
        return first;
    if (!first && last)
        return last;
    if (first && last)
        return object_exists(first->second) ? first : last;
    return nullopt;
}

namespace
{
// Records written using older Windows text streams contain CRLF. Preserve
// spaces in path fields; strip only the record terminator.
bool record_line(istream& input, string& line)
{
    if (!getline(input, line))
        return false;
    if (!line.empty() && line.back() == '\r')
        line.pop_back();
    return true;
}
}

map<string, string> read_index_at(const std::filesystem::path& path)
{
    map<string, string> index;
    if (!std::filesystem::exists(path))
        return index; // a freshly initialized repository has no index
    ifstream input(path);
    if (!input)
        throw runtime_error("cannot open index: " + path.string());
    bool v2 = false;
    size_t number = 0;
    string row;
    while (record_line(input, row))
    {
        ++number;
        if (number == 1 && row == index_format_marker)
        {
            v2 = true;
            continue;
        }
        if (row.empty())
            continue;
        const auto entry = v2 ? parse_hash_first(row) : parse_hash_last(row);
        if (!entry || !trackable(entry->first) || !index.emplace(entry->first, entry->second).second)
            throw runtime_error("invalid index record at " + path.string() + ":" + to_string(number));
    }
    if (input.bad())
        throw runtime_error("cannot read index: " + path.string());
    return index;
}

map<string, string> MyGit::load_index()
{
    return read_index_at(index_file);
}

void MyGit::save_index(const map<string, string> &idx)
{
    ostringstream f;
    f << index_format_marker << "\n";
    for (auto const &item : idx)
        f << item.second << " " << item.first << "\n";
    storage::replace(index_file, f.str());
}

void MyGit::save_commit_object(const Commit &c)
{
    ostringstream f;
    f << c.parent_id << "\n";
    // merge commits carry the second parent as an extra leading line; a
    // loader recognizes it by shape, so v1.4 records read unchanged
    if (!c.second_parent_id.empty())
        f << c.second_parent_id << "\n";
    f << c.timestamp << "\n"
      << c.message << "\n--FILES--\n";
    // pair lines are hash-first since 1.17, so paths hold spaces; the
    // commit id input below is untouched, which keeps every pre-1.17
    // history's ids computable by this build
    for (auto const &item : c.files)
        f << item.second << " " << item.first << "\n";
    storage::replace(std::filesystem::path(commits_dir) / c.id, f.str());
}

// commit ids are 64 lowercase hex chars; the ISO timestamp always
// carries '-' and ':', so the shape alone tells a second parent line
// from the date line that follows it
bool looks_like_commit_id(const string &line)
{
    if (line.size() != 64)
        return false;
    for (char ch : line)
        if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f')))
            return false;
    return true;
}

// one parser for the record layout, used on this store (load_commit_object)
// and on other repositories' stores (remotes, src/Remotes.cpp); the
// object_exists predicate decides the rare hash-shaped-path tie
Commit parse_commit_record(istream &f, const string &hash,
                           const function<bool(const string &)> &object_exists)
{
    Commit c;
    c.id = hash;
    if (!record_line(f, c.parent_id) || (!c.parent_id.empty() && !looks_like_commit_id(c.parent_id)))
        return Commit();
    string next;
    if (record_line(f, next) && looks_like_commit_id(next))
    {
        c.second_parent_id = next;
        record_line(f, c.timestamp);
    }
    else
    {
        c.timestamp = next;
    }
    if (c.timestamp.empty() || !record_line(f, c.message))
        return Commit();
    string line;
    while (record_line(f, line) && line != "--FILES--")
        c.message += "\n" + line;
    if (!f)
        return Commit();
    // pair lines read in either format (see parse_hash_path_line); a
    // line that fits neither shape marks a corrupt record, which reads
    // as a missing commit - the honest failure, never a wrong history
    while (record_line(f, line))
    {
        if (line.empty())
            continue;
        auto entry = parse_hash_path_line(line, object_exists);
        if (!entry || !trackable(entry->first) || !c.files.emplace(entry->first, entry->second).second)
            return Commit();
    }
    return f.bad() ? Commit() : c;
}

Commit MyGit::load_commit_object(const string &hash)
{
    if (hash.empty())
        return Commit();
    if (!looks_like_commit_id(hash))
        throw runtime_error("invalid commit id in repository");
    ifstream f((commits_dir + "/" + hash).c_str());
    if (!f)
        throw runtime_error("missing commit record: " + hash);
    auto result = parse_commit_record(f, hash, [this](const string &candidate)
                               { return file_exists(objects_dir + "/" + candidate); });
    if (result.id.empty())
        throw runtime_error("invalid commit record: " + hash);
    return result;
}

// HEAD is symbolic ("ref: refs/heads/<name>") in repos created since 1.3.
// Repos from 1.2 kept a raw commit id there, which now reads as a detached
// HEAD - old histories keep working without a migration step.
string MyGit::get_head_commit_hash()
{
    string raw = read_file(head_file);
    raw.erase(remove(raw.begin(), raw.end(), '\r'), raw.end());
    while (!raw.empty() && (raw.back() == '\n' || raw.back() == ' '))
        raw.pop_back();

    const string marker = "ref: refs/heads/";
    if (raw.rfind(marker, 0) == 0)
    {
        string ref = raw.substr(marker.size());
        if (!valid_ref_name(ref))
            throw runtime_error("invalid branch name in HEAD");
        string value = read_file(refs_dir + "/" + ref);
        value.erase(remove(value.begin(), value.end(), '\n'), value.end());
        value.erase(remove(value.begin(), value.end(), '\r'), value.end());
        return value; // empty for a brand-new branch with no commits yet
    }
    return raw;
}

// move the current ref when attached, or HEAD itself when detached
void MyGit::update_head(const string &hash)
{
    string branch = current_branch();
    if (!branch.empty())
        storage::replace(refs_dir + "/" + branch, hash);
    else
        storage::replace(head_file, hash);
}

bool MyGit::merge_in_progress()
{
    return file_exists(merge_head_file);
}

// the conflicts file lists one unmerged path per line as "<kind> <path>",
// path last so paths hold spaces; the kind is a fixed word, so the first
// token ends at the first space. Older files read identically, since
// their paths were single tokens too
vector<pair<string, string>> MyGit::load_conflicts()
{
    vector<pair<string, string>> out;
    ifstream f(conflicts_file.c_str());
    string line;
    while (getline(f, line))
    {
        line.erase(remove(line.begin(), line.end(), '\r'), line.end());
        if (line.empty())
            continue;
        const size_t sp = line.find(' ');
        if (sp == string::npos || sp + 1 >= line.size())
            continue;
        out.push_back({line.substr(0, sp), line.substr(sp + 1)});
    }
    return out;
}

// staging or removing a conflicted path marks it resolved; an empty list
// lets 'mygit commit' conclude the merge with both parents
void MyGit::resolve_conflict(const string &path)
{
    auto list = load_conflicts();
    bool found = false;
    for (auto const &item : list)
        if (item.second == path)
            found = true;
    if (!found)
        return;

    // scoped on purpose: Windows refuses to delete a file a stream still
    // holds open, so the rewrite must land and close before the remove
    {
        ofstream f(conflicts_file.c_str());
        for (auto const &item : list)
            if (item.second != path)
                f << item.first << " " << item.second << "\n";
    }
    if (list.size() == 1)
    {
        error_code ec;
        std::filesystem::remove(conflicts_file, ec);
    }
}

bool MyGit::status()
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return false;
    }

    auto idx = load_index();
    Commit head = load_commit_object(get_head_commit_hash());

    // paths still in conflict are reported on their own; they must not
    // also appear as staged or unstaged noise
    set<string> conflicted;
    for (auto const &item : load_conflicts())
        conflicted.insert(item.second);

    string branch = current_branch();
    if (branch.empty())
    {
        string h = get_head_commit_hash();
        cout << "HEAD detached at " << (h.size() > 7 ? h.substr(0, 7) : h) << endl;
    }
    else
    {
        cout << "On branch " << term::bold() << branch << term::reset() << endl;
    }
    if (merge_in_progress() && conflicted.empty())
        cout << "All conflicts fixed; run 'mygit commit' to conclude the merge." << endl;

    // a conflicted cherry-pick announces itself, like git does; the
    // marker only exists while the pick is unresolved, so its presence
    // is the state
    if (file_exists(cherry_pick_file))
    {
        string pick_id = read_file(cherry_pick_file);
        while (!pick_id.empty() && (pick_id.back() == '\n' || pick_id.back() == '\r'))
            pick_id.pop_back();
        cout << "You are currently cherry-picking commit "
             << (pick_id.size() >= 7 ? pick_id.substr(0, 7) : pick_id)
             << "." << endl;
    }

    // diff between the last commit and the staging area; a path tracked by
    // HEAD but missing from the index is a staged deletion (mygit rm)
    bool staged_any = false;
    set<string> reported;
    for (auto const &item : idx)
    {
        if (conflicted.count(item.first))
            continue;
        auto it = head.files.find(item.first);
        if (it == head.files.end() || it->second != item.second)
        {
            if (!staged_any)
            {
                cout << term::bold() << "Changes to be committed:" << term::reset() << endl;
                staged_any = true;
            }
            cout << (it == head.files.end() ? "  new file:   " : "  modified:   ")
                 << term::green() << item.first << term::reset() << endl;
            reported.insert(item.first);
        }
    }
    for (auto const &item : head.files)
    {
        if (conflicted.count(item.first))
            continue;
        if (!idx.count(item.first))
        {
            if (!staged_any)
            {
                cout << term::bold() << "Changes to be committed:" << term::reset() << endl;
                staged_any = true;
            }
            cout << "  deleted:    "
                 << term::red() << item.first << term::reset() << endl;
            reported.insert(item.first);
        }
    }

    // files whose on-disk content drifted away from the staged snapshot
    bool dirty_any = false;
    for (auto const &item : idx)
    {
        if (conflicted.count(item.first))
            continue;
        if (!file_exists(item.first))
        {
            if (!dirty_any)
            {
                cout << term::bold() << "Changes not staged for commit:" << term::reset() << endl;
                dirty_any = true;
            }
            cout << "  deleted:  "
                 << term::red() << item.first << term::reset() << endl;
            continue;
        }
        if (hash_content(read_file(item.first)) != item.second)
        {
            if (!dirty_any)
            {
                cout << term::bold() << "Changes not staged for commit:" << term::reset() << endl;
                dirty_any = true;
            }
            cout << "  modified: "
                 << term::red() << item.first << term::reset() << endl;
        }
    }

    // files in the tree that no commit or index entry knows about
    namespace fs = std::filesystem;
    set<string> untracked;
    error_code ec;
    for (auto it = fs::recursive_directory_iterator(".", fs::directory_options::skip_permission_denied, ec);
         it != fs::recursive_directory_iterator(); it.increment(ec))
    {
        if (ec)
            break;
        fs::path p = it->path();
        if (it->is_directory(ec))
        {
            // the store, one component deep, never gets walked into. The
            // spelling differs per platform ("./.mygit" vs ".\.mygit"),
            // so compare the last component and the parent, not the string
            fs::path parent = p.parent_path();
            if (p.filename() == root_dir && (parent == "." || parent.empty()))
                it.disable_recursion_pending(); // never walk into the store
            continue;
        }
        string path = p.string();
        // strip the leading "./" (POSIX) or ".\" (Windows) the iterator
        // starts with, then fold separators to the '/' the index and the
        // commit records use
        if (path.rfind("./", 0) == 0 || path.rfind(".\\", 0) == 0)
            path = path.substr(2);
        std::replace(path.begin(), path.end(), '\\', '/');
        if (reported.count(path) || idx.count(path) || head.files.count(path))
            continue;
        if (is_ignored(path))
            continue;
        untracked.insert(path);
    }

    // unmerged paths sit between the staged and unstaged sections, like git
    auto conflicts = load_conflicts();
    if (!conflicts.empty())
    {
        cout << term::bold() << "Unmerged paths:" << term::reset() << endl;
        for (auto const &item : conflicts)
        {
            // kind names which side deleted, when that is the conflict
            const string &kind = item.first;
            string label = "both modified: ";
            if (kind == "delete-modify" || kind == "rename-delete")
                label = "deleted by them: ";
            else if (kind == "modify-delete" || kind == "delete-rename")
                label = "deleted by us:   ";
            cout << "  " << label
                 << term::red() << item.second << term::reset() << endl;
        }
        // a merge concludes with a two-parent commit on a plain 'mygit
        // commit'; a conflicted revert is single-parent, so it needs -m
        cout << (merge_in_progress()
                     ? "fix conflicts, 'mygit add' each resolved file, then commit"
                     : "fix conflicts, 'mygit add' each resolved file, "
                       "then 'mygit commit -m' the result")
             << endl;
        return true;
    }

    if (!untracked.empty())
    {
        cout << term::bold() << "Untracked files:" << term::reset() << endl;
        for (auto const &path : untracked)
            cout << "  " << term::red() << path << term::reset() << endl;
        cout << "nothing added to commit (stage files with 'mygit add')" << endl;
        return true;
    }

    if (!staged_any && !dirty_any && !merge_in_progress())
        cout << "nothing to commit, working tree clean" << endl;
    else if (!staged_any && !merge_in_progress())
        cout << "no changes added to commit (stage with 'mygit add')" << endl;
    return true;
}

bool MyGit::diff(bool staged, const string &ref_a, const string &ref_b)
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return false;
    }

    // named refs resolve up front, so a typo fails before any output.
    // "commit" ids can be full or prefix hashes; branches, tags and
    // remote-tracking refs all speak through resolve_target
    string hash_a, hash_b;
    if (!ref_a.empty())
    {
        string kind;
        hash_a = resolve_target(ref_a, kind);
        if (hash_a.empty())
        {
            cerr << "fatal: bad revision '" << ref_a
                 << "' - name a branch, a tag or a commit id here." << endl;
            return false;
        }
    }
    if (!ref_b.empty())
    {
        string kind;
        hash_b = resolve_target(ref_b, kind);
        if (hash_b.empty())
        {
            cerr << "fatal: bad revision '" << ref_b
                 << "' - name a branch, a tag or a commit id here." << endl;
            return false;
        }
    }

    // one snapshot as a path->content map, read straight from the object
    // store; the working-tree side reads disk instead
    auto tree_of = [&](const string &hash, map<string, string> &out)
    {
        Commit c = load_commit_object(hash);
        for (auto const &item : c.files)
            out[item.first] = storage::read(objects_dir + "/" + item.second);
    };

    auto index = load_index();

    // which snapshots are being compared:
    //   no refs   -> unstaged: index vs the working tree
    //                staged:   last commit vs the index
    //   one ref   -> that snapshot vs the working tree
    //                (staged: vs the index)
    //   two refs  -> snapshot vs snapshot (--staged is refused in main)
    map<string, string> base, target;
    string header; // printed first whenever a ref names the comparison
    if (!hash_a.empty() && !hash_b.empty())
    {
        tree_of(hash_a, base);
        tree_of(hash_b, target);
        header = "diff between '" + ref_a + "' (" + hash_a.substr(0, 7)
                 + ") and '" + ref_b + "' (" + hash_b.substr(0, 7) + ")";
    }
    else if (!hash_a.empty())
    {
        tree_of(hash_a, base);
        if (staged)
        {
            for (auto const &item : index)
                target[item.first] = storage::read(objects_dir + "/" + item.second);
            header = "diff between '" + ref_a + "' (" + hash_a.substr(0, 7)
                     + ") and the index";
        }
        else
        {
            // the working tree side covers every path the ref or the
            // index tracks; absent from target means deleted on disk
            set<string> tracked;
            for (auto const &item : base)
                tracked.insert(item.first);
            for (auto const &item : index)
                tracked.insert(item.first);
            for (const string &path : tracked)
                if (file_exists(path))
                    target[path] = read_file(path);
            header = "diff between '" + ref_a + "' (" + hash_a.substr(0, 7)
                     + ") and the working tree";
        }
    }
    else
    {
        Commit head = load_commit_object(get_head_commit_hash());
        if (staged)
        {
            for (auto const &item : head.files)
                base[item.first] = storage::read(objects_dir + "/" + item.second);
            for (auto const &item : index)
                target[item.first] = storage::read(objects_dir + "/" + item.second);
        }
        else
        {
            for (auto const &item : index)
            {
                base[item.first] = storage::read(objects_dir + "/" + item.second);
                if (file_exists(item.first))
                    target[item.first] = read_file(item.first);
                // absent from target means deleted on disk
            }
        }
    }

    if (!header.empty())
        cout << header << endl;

    set<string> paths;
    for (auto const &item : base)
        paths.insert(item.first);
    for (auto const &item : target)
        paths.insert(item.first);

    bool any = false;
    for (const string &path : paths)
    {
        string old_text = base.count(path) ? base[path] : "";
        string new_text = target.count(path) ? target[path] : "";
        if (old_text == new_text)
            continue;

        if (any)
            cout << endl;
        any = true;

        bool deleted = base.count(path) && !target.count(path);
        bool added = !base.count(path) && target.count(path);
        cout << term::bold() << "diff -- " << path;
        if (deleted)
            cout << " (deleted)";
        else if (added)
            cout << " (new file)";
        cout << term::reset() << endl;

        // colors are applied here rather than baked into the diff, so the
        // diffing helpers stay usable as plain data
        for (const diffing::Hunk &h : diffing::hunks(old_text, new_text))
        {
            cout << term::cyan() << diffing::hunk_header(h) << term::reset() << endl;
            for (const string &line : h.lines)
            {
                const char *paint = term::paint("");
                if (line.rfind("+", 0) == 0)
                    paint = term::green();
                else if (line.rfind("-", 0) == 0)
                    paint = term::red();
                cout << paint << line << term::reset() << endl;
            }
        }
    }
    return true;
}

bool MyGit::show(const string &hash)
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return false;
    }

    string kind;
    string resolved = resolve_target(hash, kind);
    if (kind.empty())
    {
        cerr << "Error: Commit " << hash << " not found." << endl;
        return false;
    }

    Commit c = load_commit_object(resolved);
    cout << "commit " << term::yellow() << c.id << term::reset() << endl;
    if (kind == "tag")
        cout << "tag " << hash << endl;
    if (kind == "branch")
        cout << "branch " << hash << endl;
    if (!c.parent_id.empty())
        cout << "parent " << c.parent_id << endl;
    if (!c.second_parent_id.empty())
        cout << "parent " << c.second_parent_id << endl;
    cout << "Date:    " << c.timestamp << endl;
    cout << "Message: " << c.message << endl;
    cout << "Files:" << endl;
    for (auto const &item : c.files)
        cout << "  " << left << setw(28) << item.first
             << storage::read(objects_dir + "/" + item.second).size() << " bytes" << endl;
    return true;
}

// plumbing, like git cat-file: given a hash (or a unique prefix of one),
// dump the raw bytes of the object or the commit record it names. This is
// the tool the docs use to prove the store is exactly what INTERNALS.md
// says it is - no decoration, no interpretation.
bool MyGit::cat_file(const string &hash)
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return false;
    }

    namespace fs = std::filesystem;
    error_code ec;

    if (hash.empty() || hash.size() > 64 || hash.find_first_not_of("0123456789abcdef") != string::npos)
        throw runtime_error("expected a hexadecimal object id or prefix");

    // exact name first, then a unique prefix among objects and commits
    auto exact = [this, &hash](const string &dir) {
        return file_exists(dir + "/" + hash) ? dir + "/" + hash : "";
    };
    if (string path = exact(objects_dir); !path.empty())
    {
        cout << read_file(path);
        return true;
    }
    if (string path = exact(commits_dir); !path.empty())
    {
        cout << read_file(path);
        return true;
    }

    int matches = 0;
    string hit;
    for (const string &dir : {objects_dir, commits_dir})
    {
        for (const auto &entry : fs::directory_iterator(dir, ec))
        {
            string name = entry.path().filename().string();
            if (name.rfind(hash, 0) == 0)
            {
                ++matches;
                hit = entry.path().string();
            }
        }
        ec.clear();
    }
    if (matches > 1)
    {
        cerr << "error: short object id '" << hash << "' is ambiguous." << endl;
        return false;
    }
    if (matches == 1)
    {
        cout << read_file(hit);
        return true;
    }
    cerr << "error: object '" << hash << "' not found." << endl;
    return false;
}

bool MyGit::remove_staged(const string &filename)
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return false;
    }

    auto index = load_index();
    if (index.erase(filename) == 0)
    {
        cerr << "error: '" << filename << "' is not staged." << endl;
        return false;
    }
    save_index(index);
    cout << "Unstaged '" << filename << "'" << endl;
    return true;
}

// like git rm: the file leaves the working tree and the deletion is staged
// (status shows it under "Changes to be committed" until the next commit)
bool MyGit::remove_file(const string &filename)
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return false;
    }

    auto index = load_index();
    Commit head = load_commit_object(get_head_commit_hash());
    bool in_index = index.count(filename) > 0;
    bool in_head = head.files.count(filename) > 0;

    if (!in_index && !in_head)
    {
        cerr << "error: '" << filename << "' is not tracked; nothing to remove." << endl;
        return false;
    }

    // refuse to destroy unsaved work silently, like git rm does
    if (in_index && file_exists(filename) &&
        hash_content(read_file(filename)) != index[filename])
    {
        cerr << "error: '" << filename
             << "' has changes staged in the index but differs on disk; "
             << "commit or restore it first." << endl;
        return false;
    }

    if (file_exists(filename))
        remove(filename.c_str());
    index.erase(filename);
    save_index(index);
    // deleting a conflicted path is also a valid resolution (accept the
    // deletion side of a modify/delete conflict)
    resolve_conflict(filename);
    cout << "Removed '" << filename << "'" << endl;
    return true;
}

bool MyGit::restore(const string &filename)
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return false;
    }

    Commit head = load_commit_object(get_head_commit_hash());
    if (head.id.empty())
    {
        cerr << "error: no commits yet; nothing to restore from." << endl;
        return false;
    }

    auto it = head.files.find(filename);
    if (it == head.files.end())
    {
        cerr << "error: '" << filename << "' is not tracked by HEAD; "
             << "nothing to restore." << endl;
        return false;
    }

    const string bytes = storage::read(std::filesystem::path(objects_dir) / it->second);
    if (hash_content(bytes) != it->second)
        throw runtime_error("object checksum mismatch: " + it->second);
    write_file(filename, bytes);
    cout << "Restored '" << filename << "' from HEAD" << endl;
    return true;
}

bool MyGit::unstage(const string &filename)
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return false;
    }

    // an unresolved conflict needs a resolution (add) or an abort, not an
    // unstage that would hide the path from status's Unmerged section while
    // the merge state still points at it
    for (const auto &conflict : load_conflicts())
    {
        // the pairs are (kind, path): "content conf.txt"
        if (conflict.second == filename)
        {
            cerr << "error: '" << filename << "' is an unresolved merge conflict;"
                 << " stage a resolution with 'mygit add' or run"
                 << " 'mygit merge --abort'." << endl;
            return false;
        }
    }

    auto index = load_index();
    auto entry = index.find(filename);
    if (entry == index.end())
    {
        cerr << "error: '" << filename << "' did not match any staged file." << endl;
        return false;
    }

    Commit head = load_commit_object(get_head_commit_hash());
    auto in_head = head.files.find(filename);
    if (in_head != head.files.end())
        index[filename] = in_head->second; // back to the committed version
    else
        index.erase(entry); // a newly staged file goes back to untracked
    save_index(index);
    cout << "Unstaged '" << filename << "'" << endl;
    return true;
}

// a tracked file with content that differs from the index blocks checkout,
// so the guard can refuse before anything gets overwritten
bool MyGit::working_tree_dirty()
{
    auto index = load_index();
    for (auto const &item : index)
    {
        if (!file_exists(item.first))
            return true;
        if (hash_content(read_file(item.first)) != item.second)
            return true;
    }
    return false;
}

// -----------------------------------------------------------------------
// .mygitignore
//
// one pattern per line, '#' starts a comment:
//   no slash      -> matches a path component anywhere ("*.log", "build")
//   with slash    -> anchored to the repo root ("docs/*.md")
//   trailing '/'  -> the pattern names a directory; everything under it
//                    is ignored too
// '*' matches any run of characters within one component, '?' exactly one.
// -----------------------------------------------------------------------
namespace
{
    bool glob_match(const string &pattern, const string &text, size_t p = 0, size_t t = 0)
    {
        while (true)
        {
            if (p == pattern.size())
                return t == text.size();
            char pc = pattern[p];
            if (pc == '*')
            {
                for (size_t k = t; k <= text.size(); ++k)
                    if (glob_match(pattern, text, p + 1, k))
                        return true;
                return false;
            }
            if (t == text.size())
                return false;
            char tc = text[t];
            bool ok = (pc == '?') ? (tc != '/') : (pc == tc);
            if (!ok)
                return false;
            ++p;
            ++t;
        }
    }

    string trim_line(string line)
    {
        while (!line.empty() && (line.back() == ' ' || line.back() == '\r'))
            line.pop_back();
        size_t start = line.find_first_not_of(' ');
        if (start == string::npos)
            return "";
        return line.substr(start);
    }

    bool matches_pattern(const string &pattern, const string &path)
    {
        string pat = pattern;
        bool is_dir = !pat.empty() && pat.back() == '/';
        if (is_dir)
            pat.pop_back();

        if (pat.find('/') == string::npos)
        {
            // component match: any piece of the path, basename included
            size_t start = 0;
            if (glob_match(pat, path))
                return true;
            while (start <= path.size())
            {
                size_t slash = path.find('/', start);
                string component = path.substr(start,
                                               (slash == string::npos ? path.size() : slash) - start);
                if (glob_match(pat, component))
                    return true;
                if (slash == string::npos)
                    break;
                start = slash + 1;
            }
            return false;
        }

        if (glob_match(pat, path))
            return true;
        if (is_dir && path.rfind(pat + "/", 0) == 0)
            return true; // everything inside an ignored directory
        return false;
    }
}

bool MyGit::is_ignored(const string &path)
{
    ifstream f(ignore_file.c_str());
    if (!f)
        return false;
    string line;
    while (getline(f, line))
    {
        line = trim_line(line);
        if (line.empty() || line[0] == '#')
            continue;
        if (matches_pattern(line, path))
            return true;
    }
    return false;
}
