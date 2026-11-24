#include "MyGit.hpp"
#include "SHA256.hpp"
#include "Diff.hpp"
#include "version.hpp"
#include <iomanip>
#include <iostream>
#include <fstream>
#include <sstream>
#include <ctime>
#include <set>
#include <sys/stat.h>
#include <filesystem>
#include <algorithm>

#ifdef _WIN32
#include <direct.h>
#define MYGIT_MKDIR(p) _mkdir((p).c_str())
#else
#define MYGIT_MKDIR(p) mkdir((p).c_str(), 0755)
#endif

using namespace std;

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
void MyGit::create_dir(const string &path)
{
    MYGIT_MKDIR(path);
}

void MyGit::init()
{
    if (directory_exists(root_dir))
    {
        cout << "Error: Repository already exists." << endl;
        return;
    }
    // mkdir() does not create parents, so the root must come first
    create_dir(root_dir);
    create_dir(objects_dir);
    create_dir(commits_dir);
    write_file(head_file, "");
    cout << "Initialized empty MyGit repository in .mygit/" << endl;
}

void MyGit::add(const string &filename)
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return;
    }

    string content = read_file(filename);
    if (content.empty() && fstream(filename).fail())
    {
        cerr << "Error: File '" << filename << "' not found." << endl;
        return;
    }

    string file_hash = hash_content(content);
    write_file(objects_dir + "/" + file_hash, content);

    auto index = load_index();
    index[filename] = file_hash;
    save_index(index);
    cout << "Staged file: " << filename << endl;
}

void MyGit::commit(const string &message)
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return;
    }

    auto index = load_index();
    if (index.empty())
    {
        cout << "Nothing to commit (staging area empty)." << endl;
        return;
    }

    Commit head = load_commit_object(get_head_commit_hash());
    if (!head.id.empty() && index == head.files)
    {
        cout << "Nothing to commit (staging area matches last commit)." << endl;
        return;
    }

    Commit c;
    c.parent_id = head.id;
    c.message = message;
    c.timestamp = get_current_time();
    c.files = index;

    // the id covers the parent, the message, the time and the exact
    // content being committed, so identical snapshots collapse to one id
    stringstream ss;
    ss << c.parent_id << c.message << c.timestamp;
    for (auto const &item : c.files)
        ss << item.first << item.second;
    c.id = hash_content(ss.str());

    // sum up the byte size of every object going into this snapshot
    size_t total_bytes = 0;
    for (auto const &item : c.files)
        total_bytes += read_file(objects_dir + "/" + item.second).size();

    save_commit_object(c);
    update_head(c.id);
    save_index(c.files); // staging area now matches HEAD, like git

    cout << "[master " << c.id.substr(0, 7) << "] " << c.message
         << " - " << c.files.size() << " file"
         << (c.files.size() == 1 ? "" : "s")
         << ", " << total_bytes << " bytes" << endl;
}

void MyGit::log(bool oneline)
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return;
    }

    string current = get_head_commit_hash();
    if (current.empty())
    {
        cout << "No commits found." << endl;
        return;
    }

    while (!current.empty())
    {
        Commit c = load_commit_object(current);
        if (c.id.empty())
            break;

        if (oneline)
        {
            cout << "* " << c.id.substr(0, 7) << " " << c.message << endl;
        }
        else
        {
            cout << "Commit:  " << c.id << endl;
            cout << "Date:    " << c.timestamp << endl;
            cout << "Message: " << c.message << endl;
            cout << "-----------------------------------" << endl;
        }
        current = c.parent_id;
    }
}

void MyGit::checkout(const string &hash)
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return;
    }

    // log prints 7-char hashes, so checkout should accept prefixes too
    string resolved = resolve_commit(hash);
    if (resolved.empty())
    {
        cerr << "Error: Commit " << hash << " not found." << endl;
        return;
    }

    Commit c = load_commit_object(resolved);

    // files tracked now but absent from the target snapshot get removed,
    // otherwise checkout would leave stale leftovers behind
    Commit head = load_commit_object(get_head_commit_hash());
    for (auto const &item : head.files)
        if (!c.files.count(item.first))
            remove(item.first.c_str());

    for (auto const &item : c.files)
    {
        string content = read_file(objects_dir + "/" + item.second);
        write_file(item.first, content);
    }
    update_head(resolved);
    save_index(c.files);
    cout << "HEAD is now at " << resolved.substr(0, 7)
         << " (" << c.files.size() << " file"
         << (c.files.size() == 1 ? "" : "s") << " restored)" << endl;
}

// exact match first, then a unique prefix match against commit ids
string MyGit::resolve_commit(const string &prefix)
{
    if (prefix == "HEAD")
        return get_head_commit_hash();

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
    time_t now = time(0);
    string dt = ctime(&now);
    if (!dt.empty())
        dt.pop_back();
    return dt;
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
    ofstream f(path.c_str(), ios::binary);
    f << content;
}

map<string, string> MyGit::load_index()
{
    map<string, string> idx;
    ifstream f(index_file.c_str());
    string name, hash_val;
    while (f >> name >> hash_val)
        idx[name] = hash_val;
    return idx;
}

void MyGit::save_index(const map<string, string> &idx)
{
    ofstream f(index_file.c_str());
    for (auto const &item : idx)
        f << item.first << " " << item.second << endl;
}

void MyGit::save_commit_object(const Commit &c)
{
    ofstream f((commits_dir + "/" + c.id).c_str());
    f << c.parent_id << "\n"
      << c.timestamp << "\n"
      << c.message << "\n--FILES--\n";
    for (auto const &item : c.files)
        f << item.first << " " << item.second << endl;
}

Commit MyGit::load_commit_object(const string &hash)
{
    Commit c;
    ifstream f((commits_dir + "/" + hash).c_str());
    if (!f)
        return c;
    c.id = hash;
    getline(f, c.parent_id);
    getline(f, c.timestamp);
    getline(f, c.message);
    string line;
    while (getline(f, line) && line != "--FILES--")
        ;
    string n, h_val;
    while (f >> n >> h_val)
        c.files[n] = h_val;
    return f.close(), c;
}

string MyGit::get_head_commit_hash()
{
    string h = read_file(head_file);
    h.erase(remove(h.begin(), h.end(), '\n'), h.end());
    h.erase(remove(h.begin(), h.end(), '\r'), h.end());
    return h;
}

void MyGit::update_head(const string &hash)
{
    write_file(head_file, hash);
}

void MyGit::status()
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return;
    }

    auto idx = load_index();
    Commit head = load_commit_object(get_head_commit_hash());

    cout << "On branch master" << endl;

    // diff between the last commit and the staging area
    bool staged_any = false;
    for (auto const &item : idx)
    {
        auto it = head.files.find(item.first);
        if (it == head.files.end() || it->second != item.second)
        {
            if (!staged_any)
            {
                cout << "Changes to be committed:" << endl;
                staged_any = true;
            }
            cout << (it == head.files.end() ? "  new file: " : "  modified: ")
                 << item.first << endl;
        }
    }
    if (!staged_any)
        cout << "nothing to commit (stage files with 'mygit add')" << endl;

    // files whose on-disk content drifted away from the staged snapshot
    bool dirty_any = false;
    for (auto const &item : idx)
    {
        if (!file_exists(item.first))
        {
            if (!dirty_any)
            {
                cout << "Changes not staged for commit:" << endl;
                dirty_any = true;
            }
            cout << "  deleted:  " << item.first << endl;
            continue;
        }
        if (hash_content(read_file(item.first)) != item.second)
        {
            if (!dirty_any)
            {
                cout << "Changes not staged for commit:" << endl;
                dirty_any = true;
            }
            cout << "  modified: " << item.first << endl;
        }
    }
}

void MyGit::diff(bool staged)
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return;
    }

    auto index = load_index();
    Commit head = load_commit_object(get_head_commit_hash());

    // which snapshots are being compared:
    //   unstaged  -> index vs the working tree
    //   staged    -> last commit vs the index
    map<string, string> base, target;
    if (staged)
    {
        for (auto const &item : head.files)
            base[item.first] = read_file(objects_dir + "/" + item.second);
        for (auto const &item : index)
            target[item.first] = read_file(objects_dir + "/" + item.second);
    }
    else
    {
        for (auto const &item : index)
        {
            base[item.first] = read_file(objects_dir + "/" + item.second);
            if (file_exists(item.first))
                target[item.first] = read_file(item.first);
            // absent from target means deleted on disk
        }
    }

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
        cout << "diff -- " << path;
        if (deleted)
            cout << " (deleted)";
        else if (added)
            cout << " (new file)";
        cout << endl;

        cout << diffing::unified(old_text, new_text);
    }
}

void MyGit::show(const string &hash)
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return;
    }

    string resolved = resolve_commit(hash);
    if (resolved.empty())
    {
        cerr << "Error: Commit " << hash << " not found." << endl;
        return;
    }

    Commit c = load_commit_object(resolved);
    cout << "commit " << c.id << endl;
    if (!c.parent_id.empty())
        cout << "parent " << c.parent_id << endl;
    cout << "Date:    " << c.timestamp << endl;
    cout << "Message: " << c.message << endl;
    cout << "Files:" << endl;
    for (auto const &item : c.files)
        cout << "  " << left << setw(28) << item.first
             << read_file(objects_dir + "/" + item.second).size() << " bytes" << endl;
}

void MyGit::remove_staged(const string &filename)
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return;
    }

    auto index = load_index();
    if (index.erase(filename) == 0)
    {
        cerr << "error: '" << filename << "' is not staged." << endl;
        return;
    }
    save_index(index);
    cout << "Unstaged '" << filename << "'" << endl;
}