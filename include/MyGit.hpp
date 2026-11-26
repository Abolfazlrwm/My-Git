#ifndef MYGIT_HPP
#define MYGIT_HPP

#include <string>
#include <vector>
#include <map>

//استراکچر برای سیو اطلاعات هر کامیت
struct Commit
{
    std::string id;
    std::string parent_id;
    std::string message;
    std::string timestamp;
    std::map<std::string, std::string> files;
};

class MyGit
{
public:
    MyGit();

    bool repo_exists();

    void init();
    void add(const std::string &filename);
    void commit(const std::string &message);
    void log(bool oneline = false);
    void checkout(const std::string &target);
    void status();
    void diff(bool staged = false);
    void show(const std::string &commit_hash);
    void remove_staged(const std::string &filename);
    void remove_file(const std::string &filename);
    void restore(const std::string &filename);

    void create_branch(const std::string &name);
    void list_branches();
    bool delete_branch(const std::string &name, bool force);
    bool merge(const std::string &name);

    void create_tag(const std::string &name, const std::string &hash);
    void list_tags();

private:
    const std::string root_dir = ".mygit";
    const std::string objects_dir = ".mygit/objects";
    const std::string commits_dir = ".mygit/commits";
    const std::string refs_dir = ".mygit/refs/heads";
    const std::string tags_dir = ".mygit/tags";
    const std::string head_file = ".mygit/HEAD";
    const std::string index_file = ".mygit/index";
    const std::string ignore_file = ".mygitignore";

    bool directory_exists(const std::string &path);
    bool file_exists(const std::string &path);
    void create_dir(const std::string &path);
    std::string hash_content(const std::string &content);
    std::string get_current_time();
    std::string read_file(const std::string &path);
    void write_file(const std::string &path, const std::string &content);

    std::map<std::string, std::string> load_index();
    void save_index(const std::map<std::string, std::string> &index);
    void save_commit_object(const Commit &commit);
    Commit load_commit_object(const std::string &hash);
    std::string get_head_commit_hash();
    void update_head(const std::string &commit_hash);
    std::string resolve_commit(const std::string &prefix);

    // refs and tags (implemented in src/Refs.cpp)
    std::string current_branch();
    bool valid_ref_name(const std::string &name);
    std::string ref_path(const std::string &name);
    bool branch_exists(const std::string &name);
    bool tag_exists(const std::string &name);
    std::string resolve_target(const std::string &name, std::string &kind);
    void restore_tree(const Commit &target);
    bool is_ancestor(const std::string &ancestor, const std::string &from, int depth = 0);
    bool working_tree_dirty();

    // .mygitignore matching
    bool is_ignored(const std::string &path);
};

#endif
