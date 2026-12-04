#ifndef MYGIT_HPP
#define MYGIT_HPP

#include <string>
#include <vector>
#include <map>

// a commit is one snapshot: its id, parent chain, message, timestamp
// and the exact file->object map it captured. A merge commit carries a
// second parent; every other field matches the v1.0 format
struct Commit
{
    std::string id;
    std::string parent_id;
    std::string second_parent_id; // empty except on merge commits
    std::string message;
    std::string timestamp;
    std::map<std::string, std::string> files;
};

class MyGit
{
public:
    MyGit();

    bool repo_exists();

    // every command reports success so main() can set a proper exit code
    bool init();
    bool clone_repo(const std::string &src, const std::string &dst);
    bool add(const std::string &filename);
    bool commit(const std::string &message);
    bool log(bool oneline = false);
    bool checkout(const std::string &target);
    bool status();
    bool diff(bool staged = false);
    // per-line authorship of a file as committed (HEAD, or the optional
    // branch/tag/commit argument); engine lives in src/Blame.cpp
    bool blame(const std::string &filename, const std::string &at = "");
    bool show(const std::string &commit_hash);
    bool remove_staged(const std::string &filename);
    bool remove_file(const std::string &filename);
    bool restore(const std::string &filename);
    // 'restore --staged': the index entry goes back to HEAD's version (or
    // away entirely for a newly staged file); the working tree never moves
    bool unstage(const std::string &filename);

    bool create_branch(const std::string &name);
    bool list_branches();
    bool delete_branch(const std::string &name, bool force);
    bool merge(const std::string &name);
    bool merge_abort();
    // 'revert': an inverse commit that undoes one change; engine lives in
    // src/Revert.cpp on top of the three-way merge. mainline picks which
    // side of a merge commit to unwind (1 or 2); 0 = no -m given
    bool revert(const std::string &name, int mainline = 0);

    // 'cherry-pick': reapply one commit's change on top of HEAD through
    // the same three-way merge revert uses, roles remapped - base is the
    // commit's parent, theirs is the commit itself. mainline picks which
    // side of a merge commit to take (1 or 2); 0 = no -m given
    bool cherry_pick(const std::string &name, int mainline = 0);
    // 'cherry-pick --abort': back out of a conflicted pick, restoring the
    // pre-pick tree; refuses when unrelated work would be lost
    bool cherry_pick_abort();

    // 'grep': literal fixed-string search over the tracked working tree;
    // engine lives in src/Grep.cpp. The optional prefix narrows the walk
    // to the paths that start with it. Returns whether anything matched
    // so scripts can branch on the exit code
    bool grep(const std::string &pattern, const std::string &prefix = "");

    bool create_tag(const std::string &name, const std::string &hash);
    bool list_tags();
    bool delete_tag(const std::string &name);

    // stash: park the tracked working tree, then bring it back later.
    // pop drops the entry after a clean apply; apply always keeps it
    bool stash();
    bool stash_list();
    bool stash_pop(bool drop_after);
    bool stash_drop();

    // 'checkout -b': create the branch at HEAD and switch to it in one step
    bool checkout_new_branch(const std::string &name);

    // plumbing: dump the raw object or commit record a hash points at
    bool cat_file(const std::string &hash);

private:
    const std::string root_dir = ".mygit";
    const std::string objects_dir = ".mygit/objects";
    const std::string commits_dir = ".mygit/commits";
    const std::string refs_dir = ".mygit/refs/heads";
    const std::string tags_dir = ".mygit/tags";
    const std::string head_file = ".mygit/HEAD";
    const std::string index_file = ".mygit/index";
    const std::string ignore_file = ".mygitignore";
    const std::string merge_head_file = ".mygit/MERGE_HEAD";
    const std::string conflicts_file = ".mygit/conflicts";
    // a conflicted cherry-pick parks the picked commit id here until the
    // resolution commit lands or the pick is aborted; a clean pick never
    // creates it
    const std::string cherry_pick_file = ".mygit/CHERRY_PICK_HEAD";
    const std::string stash_file = ".mygit/stash";
    const std::string hooks_dir = ".mygit/hooks";

    bool directory_exists(const std::string &path);
    bool file_exists(const std::string &path);
    void create_dir(const std::string &path);
    std::string hash_content(const std::string &content);
    std::string get_current_time();
    std::string read_file(const std::string &path);
    void write_file(const std::string &path, const std::string &content);

    std::map<std::string, std::string> load_index();
    void save_index(const std::map<std::string, std::string> &index);
    // one file into the object store and the caller's index snapshot; the
    // explicit-file and the directory-walk paths of add() both funnel here
    bool stage_file(const std::string &path,
                    std::map<std::string, std::string> &index);
    void save_commit_object(const Commit &commit);
    Commit load_commit_object(const std::string &hash);
    std::string get_head_commit_hash();
    void update_head(const std::string &commit_hash);
    std::string resolve_commit(const std::string &prefix);

    // merge state: the pending second parent and the unmerged paths
    bool merge_in_progress();
    std::vector<std::pair<std::string, std::string>> load_conflicts();
    void resolve_conflict(const std::string &path);
    // hooks: .mygit/hooks/pre-commit may veto a commit by exiting nonzero,
    // post-commit runs after a successful one (its exit code is ignored).
    // Hooks fire for 'mygit commit' only - the automatic commit a clean
    // merge creates is hook-free, matching git's behavior for 'git merge'
    bool commit_with_parents(const std::string &message,
                             const std::string &second_parent,
                             bool run_hooks = true);
    bool run_hook(const std::string &name);

    // refs and tags (implemented in src/Refs.cpp)
    std::string current_branch();
    bool valid_ref_name(const std::string &name);
    std::string ref_path(const std::string &name);
    bool branch_exists(const std::string &name);
    bool tag_exists(const std::string &name);
    std::string resolve_target(const std::string &name, std::string &kind);
    void restore_tree(const Commit &target);
    bool is_ancestor(const std::string &ancestor, const std::string &from);
    std::string merge_base(const std::string &a, const std::string &b);
    bool working_tree_dirty();

    // .mygitignore matching
    bool is_ignored(const std::string &path);

    // stash plumbing (implemented in src/Stash.cpp): the stack file holds
    // one commit id per line, newest first; each entry is a real commit
    // object whose tree is the parked working tree
    std::vector<std::string> load_stash();
    void save_stash(const std::vector<std::string> &entries);
};

#endif
