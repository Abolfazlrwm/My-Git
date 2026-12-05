# Architecture

This document explains how the code is organized and how a command travels
through it. The companion documents cover the other halves of the story:
[INTERNALS.md](INTERNALS.md) describes the on-disk formats, and
[FAQ.md](FAQ.md) explains the decisions behind them.

## The shape of the program

MyGit is deliberately a *library-less* C++17 program: no libgit2, no zlib,
no bundled dependency — the SHA-256 implementation, the diff algorithm, the
three-way merge and the blame walk are part of the tree. Everything lives
in thirteen source files and a handful of headers:

| File | Responsibility | ~LOC |
| --- | --- | --- |
| `src/main.cpp` | argv dispatch, exit codes, help text | ~440 |
| `include/MyGit.hpp` | the `Commit` struct and the `MyGit` class interface | ~250 |
| `src/MyGit.cpp` | core commands: object store, index, status, diff, ignore, clone | ~1600 |
| `src/Refs.cpp` | branches, tags, the three-way merge machinery, symbolic HEAD, ancestry walks | ~900 |
| `src/Remotes.cpp` | the remote table, push (fast-forward + updateInstead), fetch, pull | ~650 |
| `src/Revert.cpp` | the inverse-commit engine: the merge's roles remapped | ~260 |
| `src/CherryPick.cpp` | the reapply engine: the merge's roles remapped the other way, plus `--abort` | ~330 |
| `src/Stash.cpp` | the stash stack; pop replays through the merge engine | ~330 |
| `src/Blame.cpp` | the blame engine plus the `blame` command layer | ~320 |
| `src/Grep.cpp` | literal search over the tracked working tree: engine plus command layer | ~130 |
| `src/Merge.cpp` | line-level three-way merge with conflict markers | ~230 |
| `src/Renames.cpp` | rename detection: 50% line similarity, one-to-one greedy pairing | ~110 |
| `src/Diff.cpp` | LCS line diff with git-style `@@` hunks, used by `diff`, merge and blame | ~240 |
| `src/SHA256.cpp` | FIPS 180-4 hash, hand-rolled | ~100 |
| `include/Term.hpp` | ANSI colors, TTY detection, `MYGIT_COLOR` override | ~50 |

The dependency direction is one-way:

```mermaid
flowchart TD
    M["main.cpp<br/>argv dispatch + exit codes"] --> G["MyGit class<br/>(MyGit.hpp)"]
    M --> T["term namespace<br/>(Term.hpp)"]
    G --> O["object store + index<br/>(MyGit.cpp)"]
    G --> R["refs, tags, merge<br/>(Refs.cpp)"]
    G --> RM["remotes: push/fetch/pull<br/>(Remotes.cpp)"]
    G --> S["stash stack<br/>(Stash.cpp)"]
    G --> B["blaming::blame<br/>(Blame.cpp)"]
    G --> GR["grepping::search<br/>(Grep.cpp)"]
    O --> H["hashing::sha256_hex<br/>(SHA256.cpp)"]
    O --> D["diffing::hunks<br/>(Diff.cpp)"]
    R --> MG["merging::three_way<br/>(Merge.cpp)"]
    S --> MG
    B --> D
    MG --> D
    O --> T
    R --> T

    classDef cli fill:#1a1b26,color:#e8e8e8,stroke:#555
    classDef core fill:#e8e8e8,color:#1a1b26,stroke:#999
    class M cli
    class G,O,R,S,B,GR,MG core
```

`main.cpp` is the only file that knows about `argc`/`argv`; the `MyGit`
class never parses flags. It receives an already-extracted argument
(`checkout_new_branch(name)`, not `checkout(["-b", name])`) and returns a
`bool`, which is the whole contract for the process exit code: `0` on
success, `1` on any refusal. A shell script should be able to trust
`mygit checkout missing-branch` to fail loudly.

## Three views of one repository

Everything MyGit knows lives inside `.mygit/` (see
[INTERNALS.md](INTERNALS.md) for the exact bytes). The code manipulates
that directory through three in-memory views, and almost every command is
a small combination of them:

1. **The object store** — `.mygit/objects/`, one file per unique file
   content, named by its SHA-256. Content-addressing means the store is
   append-only and naturally deduplicated: `add` hashes the bytes and
   writes the object only when it is not already there.
2. **The index** — one `path -> hash` map in memory, loaded from
   `.mygit/index` on demand. It is the staging area; a commit is
   literally "persist this map as a commit object". Since 1.17 the
   on-disk format keeps the hash first and the path last, so paths hold
   spaces; pre-1.17 files read by shape and upgrade on the first write.
3. **The ref graph** — commits form a parent graph (merge commits point
   at two parents); branches and tags are flat files pointing at commit
   ids, and `HEAD` is either symbolic (`ref: refs/heads/master`) or
   detached (a raw id).

```mermaid
flowchart LR
    WT["working tree<br/>(your files)"] --"add"--> IX["index<br/>.mygit/index"]
    IX --"commit"--> C["commit object<br/>.mygit/commits/&lt;id&gt;"]
    C --"parent_id"--> C
    C --"file bytes"--> O["object store<br/>.mygit/objects/&lt;sha256&gt;"]
    B["branches<br/>refs/heads/*"] --"tip id"--> C
    T["tags<br/>tags/*"] --"tagged id"--> C
    H["HEAD"] --"symbolic"--> B
    H --"detached: raw id"--> C
    C --"checkout / restore"--> WT
```

## How a commit happens

`mygit commit -m "msg"` is the fullest walk through the layers:

1. `main.cpp` strips `-m` and hands the message to `MyGit::commit()`.
2. The index is loaded. An empty index, or one identical to the parent's
   snapshot, refuses with exit 1 — like git, an empty commit needs a
   reason.
3. The commit id is computed as the SHA-256 of `parent_id + message +
   timestamp + every path/hash pair`. This is why identical snapshots
   collapse to one id, and why the id authenticates the whole history
   beneath it.
4. The commit record (parent, timestamp, message, `--FILES--`, then the
   path→hash map) is written to `.mygit/commits/<id>`.
5. The current ref moves: `update_head()` writes the id either to
   `refs/heads/<branch>` (attached HEAD) or into `HEAD` itself (detached).
6. The index is re-saved to match the snapshot, like git.

## How checkout and merge stay safe

`checkout` rewrites the working tree, so it guards first:

- `working_tree_dirty()` — any tracked file whose bytes no longer hash to
  its index entry blocks the switch. Refusing is cheaper than stash.
- `restore_tree()` then removes files tracked now but absent from the
  target snapshot (so switching away from a branch hides its files), and
  writes every target file from the object store.

`merge` reuses the same safety rails and adds its own: every merge —
fast-forward included — refuses over a dirty tree, `checkout` refuses
while a merge is in progress, and `merge --abort` refuses to discard
changes unrelated to the merge. The merge itself has four stages, each
with its own seam:

1. **Base finding** (`merge_base()`): collect everything reachable from
   one tip, walk from the other; the first common commit is the base.
   Unrelated histories (empty base) are refused, not guessed.
2. **Rename detection** (`renaming::detect()` in `Renames.cpp`): per
   side, the base paths that side deleted pair against the paths that
   side added at 50% line similarity, one-to-one, strongest first. A
   pair is dropped when the other side still holds both names — that is
   an independent add, and merging through it could swallow content.
   This layer is pure — two candidate lists in, rename pairs out.
3. **Per-path resolution** (`merge()` in `Refs.cpp`): hash equality
   answers most paths; survivors feed the index directly. Renamed paths
   resolve through their pair instead: the other side's edit merges
   into the new name against the old path's base content.
4. **The textual merge** (`merging::three_way()` in `Merge.cpp`): each
   side's diff is cut into edit regions, separated regions apply cleanly,
   touching regions become conflict clusters with git-style markers.
   This layer is pure — it takes three texts and returns one, which is
   what makes it testable without a repository.

```mermaid
flowchart TD
    A["merge branch"] --> B{"target reachable<br/>from HEAD?"}
    B --"yes"--> NOP["Already up to date"]
    B --"HEAD reachable"--> FF["fast-forward:<br/>restore_tree + move ref"]
    B --"diverged"--> BASE["merge_base over<br/>the parent graph"]
    BASE --"empty"--> UNREL["refuse: unrelated histories"]
    BASE --"found"--> REN["renaming::detect<br/>(Renames.cpp)"]
    REN --> PERPATH["per path: base vs ours vs theirs"]
    PERPATH --"hash resolvable"--> STAGE["stage result"]
    PERPATH --"both edited"--> TW["merging::three_way"]
    TW --"clean"--> STAGE
    TW --"touching edits"--> MARK["markers + MERGE_HEAD +<br/>conflicts list, exit 1"]
    STAGE --> COMMIT["merge commit:<br/>two parents"]
```

`checkout -b` skips the dirty-tree guard on purpose: it never touches a
file, it only creates a ref at HEAD and re-points the symbolic HEAD, so
unstaged edits ride along — the same trade git makes.

## How revert inverts the same engine

`revert` (`src/Revert.cpp`) is the three-way merge with its roles
remapped, so no second text-merge implementation exists to drift apart:

1. **Resolve** the revision through the same `resolve_target()` order
   checkout and show use (branch, tag, remote-tracking ref, commit
   id/prefix).
2. **Pick the pre-image side.** A plain commit contributes its parent;
   a merge commit refuses without `-m` and takes the chosen parent line
   (1 or 2) — git's contract, kept.
3. **The remapped three-way**: base = the commit being undone, ours =
   HEAD, theirs = that commit's parent. Every path any of the three
   snapshots mentions resolves like a merge path does: untouched-since
   files apply the reversal (the commit's add un-adds, its deletion
   restores), files HEAD edited independently feed the textual
   `merging::three_way()`, and touching edits conflict with the same
   markers — theirs labeled `parent of <hash7>`.
4. **Verdict.** Clean reversals stage and auto-commit as
   `Revert "<msg>"` (hook-free, single parent). Conflicted reversals
   write the shared `conflicts` file — so `status` lists the unmerged
   paths and `commit` refuses until every one is staged — but no
   merge-state files: the resolution commit is an ordinary single-parent
   one.

```mermaid
flowchart TD
    A["revert <rev>"] --> B{"merge in progress<br/>or dirty tree?"}
    B --"yes"--> REF["refuse, say what to do next"]
    B --"no"--> R["resolve_target: branch, tag, remote ref, hash"]
    R --> M{"merge commit?"}
    M --"yes, no -m"--> NOM["refuse: pass -m 1 (or -m 2)"]
    M --"yes, -m N"--> P["parent = chosen mainline"]
    M --"plain commit"--> P2["parent = first parent"]
    P --> TW["per path: base=commit,<br/>ours=HEAD, theirs=parent"]
    P2 --> TW
    TW --"clean"--> C["auto-commit Revert <msg>"]
    TW --"touching"--> K["markers + conflicts file,<br/>exit 1; add + commit -m resolves"]
```

## How cherry-pick re-applies through the same engine

`cherry-pick` (`src/CherryPick.cpp`) is revert's mirror: the same merge
loop with the roles remapped the other way, so the two commands share
one engine and its semantics stay symmetric:

1. **Resolve** the revision the same way revert does; a merge commit
   refuses without `-m` and takes the chosen parent line as the base.
2. **The remapped three-way**: base = the picked commit's parent, ours
   = HEAD, theirs = the picked commit. The per-path rules are the
   merge's: paths the commit never touched (`base == theirs`) keep
   whatever HEAD carries — including staying absent — one-sided edits
   apply, independent edits on the same file feed the textual
   `merging::three_way()`, and touching edits conflict with the same
   markers, theirs labeled with the picked commit's short hash.
3. **Verdict.** A clean pick stages and auto-commits hook-free as the
   original message with a `(cherry picked from <hash7>)` trailer. A
   conflicted pick writes the shared `conflicts` file plus
   `.mygit/CHERRY_PICK_HEAD`; `status` names the state, the resolution
   is `add` + `commit -m` (single parent — the marker leaves with that
   commit), and `cherry-pick --abort` restores the pre-pick tree,
   refusing when unrelated work would be lost.

```mermaid
flowchart TD
    A["cherry-pick <rev>"] --> B{"merge in progress<br/>or dirty tree?"}
    B --"yes"--> REF["refuse, say what to do next"]
    B --"no"--> R["resolve_target: branch, tag, remote ref, hash"]
    R --> M{"merge commit?"}
    M --"yes, no -m"--> NOM["refuse: pass -m 1 (or -m 2)"]
    M --"yes, -m N"--> P["base = chosen mainline"]
    M --"plain commit"--> P2["base = first parent"]
    P --> TW["per path: base=parent,<br/>ours=HEAD, theirs=commit"]
    P2 --> TW
    TW --"clean"--> C["auto-commit <msg><br/>(cherry picked from hash)"]
    TW --"touching"--> K["markers + conflicts +<br/>CHERRY_PICK_HEAD, exit 1;<br/>add + commit -m or --abort"]
```

## How remotes move history

`src/Remotes.cpp` makes two repositories talk over filesystem paths — no
network transport, no packing: objects travel as loose files exactly like
`clone` copies them. The table in `.mygit/remotes` is `name<TAB>path` lines;
every transport command re-validates that the path still holds a real
`.mygit/` store before touching anything.

```mermaid
flowchart LR
    P["push<br/>walk local DAG"] --"copy_commit_to:<br/>records + objects"--> RS["remote store"]
    P --"ref move last,<br/>fast-forward only"--> RR["remote refs/heads/<branch>"]
    P --"checked out?<br/>index==HEAD + clean disk<br/>else refuse"--> RW["remote worktree +<br/>index rewrite"]
    RS2["remote store"] --"copy_commit_from:<br/>records + objects"--> F["fetch<br/>walk remote DAG"]
    F --"tips"--> TR["refs/remotes/<remote>/<branch>"]
    F --> PL["pull"] --> MC["merge_commit<br/>(Refs.cpp)"]
```

Three decisions worth naming:

- **The ref moves last.** `push` copies every missing commit record and its
  objects first; only then does it write the remote's ref. A push that dies
  halfway leaves the remote's old tip intact — unreachable objects at worst,
  never a ref pointing at nothing.
- **Fast-forward is verified, not assumed.** The remote tip must be an
  ancestor of the pushed tip, which requires that commit in the local store;
  a tip the store has never seen refuses with fetch-first guidance instead
  of guessing. `--force` skips the check and prints `(forced update)`.
- **A checked-out remote follows the push** — the local-remote reading of
  git's `receive.denyCurrentBranch=updateInstead`. The push refuses while
  the remote's index does not match its HEAD or a touched path carries
  uncommitted edits (the refusal names the file), then materializes the
  pushed tree on the remote's disk and rewrites its index, so the other
  side can commit immediately without a stale snapshot.

`pull` deliberately reuses the merge machinery: after fetch records the
remote's tips under `refs/remotes/<remote>/<branch>`, `pull` resolves the
branch (argument, or the remote's HEAD) and calls `merge_commit` — the same
parameterized function `mygit merge origin/master` runs, since merge
resolves its target through the shared branch → tag → remote-tracking
ref → commit resolver — so fast-forward, auto-merge, conflict markers,
`MERGE_HEAD`, `status` and `merge --abort` all behave identically no
matter which ref kind named the target.

## Conventions worth keeping

- **Errors go to `stderr`, progress goes to `stdout`.** Tests grep both
  via `2>&1`, but scripts that pipe output get clean streams.
- **Refusals beat recoveries.** Where git offers a stash, MyGit refuses
  and says what to do next (`commit or 'mygit restore' them first`), and
  `merge --abort` refuses to discard changes unrelated to the merge.
  For a learning tool, the refusal is the lesson.
- **Every new command needs a failing-path exit code.** The `bool` return
  is not ceremonial; `scripts/test.sh` asserts nonzero exits for each
  rejection, so a silent `return true` on an error path fails CI.
- **One object model, two consumers.** `cat-file` dumps a commit record
  or an object byte-for-byte, which keeps the docs honest: anything
  INTERNALS.md claims about the store can be checked with the binary
  itself.

## Adding a command, at a glance

`cat-file` (v1.4) is the smallest recent example of the pattern:

1. Declare `bool cat_file(const std::string &hash);` in `MyGit.hpp`.
2. Implement it in `src/MyGit.cpp` (or `src/Refs.cpp` if it touches
   refs/tags): repo check, resolve the argument, print, `return false`
   on every refusal path.
3. Wire one `else if` in `main.cpp`, assigning to `ok`.
4. Add the line to `print_help()`, the README command table, and the
   bash completion list.
5. Add passing **and failing** cases to `scripts/test.sh`.

[DEVELOPMENT.md](DEVELOPMENT.md) walks through the same steps in detail,
including the release checklist.
