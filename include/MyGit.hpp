#ifndef MYGIT_HPP
#define MYGIT_HPP

#include <string>
#include <vector>
#include <map>
#include <functional>
#include <optional>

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

// commit-record parsing shared by this store and other repositories'
// stores (remotes read their history without copying it first): the
// record is parent, [second parent], timestamp, message, --FILES--,
// then one hash path pair per file. Records written since 1.17 keep the
// hash first, which lets paths hold spaces; older records list the path
// first and are recognized by shape. When a line could read either way
// (both ends are hash-shaped), object_exists breaks the tie: a real hash
// names an object that exists, a file named like a hash does not.
bool looks_like_commit_id(const std::string &line);
// one file->hash pair read out of a line, shared by the index and the
// commit-record readers in both stores (see src/MyGit.cpp for the shape
// rules): hash-first is the format 2 layout since 1.17, hash-last the
// pre-1.17 one
std::optional<std::pair<std::string, std::string>> parse_hash_first(const std::string &line);
std::optional<std::pair<std::string, std::string>> parse_hash_last(const std::string &line);
Commit parse_commit_record(std::istream &f, const std::string &hash,
                           const std::function<bool(const std::string &)> &object_exists);

// the first line of every index written since 1.17. Format 2 entries
// keep the hash first and the path last, so paths hold spaces; a file
// that does not open with this marker is the pre-1.17 path-first format
// and reads with the last-token-is-hash rule
inline const std::string index_format_marker = "mygit-index 2";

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
    // history newest first, from HEAD or from any branch/tag/remote-ref/
    // commit id the caller names; oneline picks the compact form and
    // limit (when > 0) caps how many of the newest commits print
    bool log(bool oneline = false, long limit = 0,
             const std::string &start = "");
    bool checkout(const std::string &target);
    bool status();
    // the diff is line-based over the snapshots each mode compares:
    //   no refs        -> unstaged: index vs working tree
    //                     staged:   last commit vs index
    //   one ref        -> that snapshot vs the working tree
    //                     (staged: vs the index)
    //   two refs       -> snapshot vs snapshot; --staged is refused
    bool diff(bool staged = false, const std::string &ref_a = "",
              const std::string &ref_b = "");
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

    // local remotes (implemented in src/Remotes.cpp): repositories talk
    // to each other over filesystem paths - no network transport, no
    // packing, objects travel as loose files exactly like 'clone' moves
    // them. push fast-forwards only; pull is fetch plus the three-way
    // merge
    bool remote_list(bool verbose);
    bool remote_add(const std::string &name, const std::string &path);
    bool remote_remove(const std::string &name);
    // move a branch or tag to the remote; an empty name pushes the
    // current branch. force overwrites a ref that would not fast-forward
    bool push(const std::string &remote, const std::string &name, bool force);
    // copy the remote's objects and branch tips into the tracking refs;
    // an empty name fetches every configured remote. The working tree is
    // never touched
    bool fetch(const std::string &remote);
    // fetch, then merge the remote branch into HEAD through the same
    // three-way engine 'merge' uses
    bool pull(const std::string &remote, const std::string &branch);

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
    // remotes: the name<TAB>path table plus where fetched branch tips land
    const std::string remotes_file = ".mygit/remotes";
    const std::string remote_refs_dir = ".mygit/refs/remotes";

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
    // the machinery behind 'mygit merge <ref>', parameterized on the
    // target commit, its display label and the ref kind, so pull can
    // merge a fetched tip through the exact same code path
    // kind names the ref family the target came from ("branch", "tag",
    // "remote", "commit") and shapes the auto-commit message; everything
    // else - markers, abort, guards - is identical across kinds
    bool merge_commit(const std::string &target, const std::string &label,
                      const std::string &kind = "branch");

    // .mygitignore matching
    bool is_ignored(const std::string &path);

    // stash plumbing (implemented in src/Stash.cpp): the stack file holds
    // one commit id per line, newest first; each entry is a real commit
    // object whose tree is the parked working tree
    std::vector<std::string> load_stash();
    void save_stash(const std::vector<std::string> &entries);

    // remotes plumbing (implemented in src/Remotes.cpp)
    std::vector<std::pair<std::string, std::string>> load_remotes();
    std::string remote_path_for(const std::string &name);
    // shared front matter for push/fetch/pull: the remote must be
    // configured and the path it names must still hold a repository;
    // the resolved path comes back through `path`
    bool remote_ready(const std::string &name, std::string &path);
    // the branch a remote checkout currently has out (its HEAD); empty
    // when the remote is detached
    std::string remote_head_branch(const std::string &path);
    // walk a history from tip, stopping wherever the other store already
    // holds the commit; returns tip-first, newest first
    std::vector<std::string> missing_history(
        const std::string &tip,
        const std::function<bool(const std::string &)> &have,
        const std::function<Commit(const std::string &)> &load);
    // read a commit record out of another repository's store
    Commit load_commit_at(const std::string &repo_root, const std::string &hash);
    // copy one commit record and every object its tree references across
    // stores: _to pushes this history into the remote, _from pulls the
    // remote's history in. false when the record is missing at the source
    bool copy_commit_to(const std::string &repo_root, const std::string &hash);
    bool copy_commit_from(const std::string &repo_root, const std::string &hash);
};

#endif
