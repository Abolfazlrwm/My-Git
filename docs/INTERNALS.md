# Internals

Everything MyGit does happens inside a single `.mygit/` directory, and
every artifact in it is plain text. This document describes the formats
so the next person (usually future me) can poke around without reading
all of the code first.

## Layout

```
.mygit/
├── objects/     # one file per unique file content, named by its hash
├── commits/     # one file per commit, named by the commit id
├── refs/heads/  # one file per branch, containing its tip commit id
├── refs/remotes/ # fetched remote branch tips: <remote>/<branch>
├── tags/        # one file per tag, containing the tagged commit id
├── remotes      # the remote table: "name<TAB>path" per line
├── index        # staging area: object hash -> path, one entry per line
│               #   (format 2 since 1.17: "mygit-index 2" marker, hash first,
│               #   path last so paths hold spaces; pre-1.17 files are
│               #   path-first and upgrade on the first staging write)
├── HEAD         # "ref: refs/heads/<branch>", or a commit id when detached
├── MERGE_HEAD   # second parent of a merge in progress (conflicted merges only)
├── CHERRY_PICK_HEAD  # the picked commit id of a conflicted cherry-pick
├── conflicts    # unmerged paths of a conflicted merge, revert or cherry-pick:
│               #   "<kind> <path>" per line, path last so paths hold spaces
├── stash        # parked working trees: one stash-commit id per line, newest first
└── hooks/       # user scripts: pre-commit gates a commit, post-commit observes it
```

## Objects

`mygit add path` reads the file's bytes and writes them, uncompressed,
to `.mygit/objects/<sha256 of the bytes>`. A file containing exactly
`MyGit stores every file as an object keyed by its hash.\n` lands as:

```
.mygit/objects/165245421fa8be6cc67ead6130a3dc539390ebc77945071b1d7dd696c2d9a7bb
```

Implications:

- identical content shares one object; re-adding rewrites the same file
- the naming is checked against coreutils `sha256sum` in `scripts/test.sh`,
  so a silent hash regression cannot pass CI
- the store is uncompressed. Git adds zlib and packfiles once there is
  enough data to be worth compressing; so far there is not

## Index

`.mygit/index` is a flat map, one entry per line. Since 1.17 the file is
format 2: a marker line names the format, and each entry lists the object
hash first, one space, then the path — which may hold spaces:

```
mygit-index 2
165245421fa8be6cc67ead6130a3dc539390ebc77945071b1d7dd696c2d9a7bb README.md
6cc65d16bafa8971dadf3839dcb78549ec09a73cd032dc8c28f8b80e80b638d2 a dir/inner file.txt
```

The hash is a fixed 64-hex field, so the separator position is fixed and
the reader takes everything after it as the path. Files without the
marker are format 1 (pre-1.17): `path hash` pairs, parsed with the
last-token-is-hash rule — which also recovers spaced paths an old binary
had written into the file. Any command that writes the index writes
format 2, so a repository upgrades on its first staging write after an
upgrade; old records and old commit files read unchanged, forever.

`add` upserts a line, `rm` and `rm --cached` remove it. There is no
directory model: entries are just strings, so `src/main.cpp` works but
empty directories are invisible to the tool. A path holding a line break
cannot be tracked — every format here is line-based — and `add` refuses
it up front rather than letting it mis-parse later.

## Refs

A branch is a single file in `refs/heads/` whose content is the tip commit
id — nothing else. `branch dev` copies the current HEAD id into
`refs/heads/dev`; a commit updates the file HEAD points at; merge (when it
is a fast-forward) moves the file forward. That is the whole model, and it
is why deleting a branch can never lose objects — the commits stay in
`commits/` either way.

HEAD is symbolic: it contains `ref: refs/heads/master`, resolved on every
read. Checking out a branch rewrites the marker; checking out a tag or a
commit id writes the raw id into HEAD instead ("detached"), which is what
keeps `checkout <hash>` from silently dragging the branch backward.

Repositories created before 1.3 kept a bare commit id in HEAD. Those still
read fine — as a detached HEAD — and `branch` + `checkout` re-attaches.

Tags are the same idea in `tags/`: name to commit id, created by `tag`,
resolved by `checkout` and `show`.

Ref and tag names follow a trimmed set of git's rules: no spaces, `~^:?*[]`,
no leading/trailing dot or dash, no `..`, no `.lock` suffix. Anything that
could escape the refs directory or collide with the lock convention is
rejected at creation.

## Merge

`merge <ref>` starts by resolving the target through the same resolver
everything else uses — branch, tag, remote-tracking ref
(`origin/master`), then a commit id/prefix (HEAD included) — and then
checks reachability: if the target tip is reachable from HEAD the command
reports "Already up to date"; if HEAD is reachable from the target, the
ref fast-forwards — the same tree rewrite checkout does, then the ref
moves. Every merge (fast-forward included) refuses when the working tree
has unstaged changes; nothing gets overwritten quietly.

Diverged histories take the three-way path:

1. **Merge base.** The closest commit reachable from both tips, found by
   walking every parent edge from one tip into a set and walking from the
   other until the first hit. Histories with no common commit at all are
   refused as unrelated — there is no honest merge base to invent.
2. **Rename detection.** Before any path is resolved, each side is
   checked for renames: the base paths that side deleted pair against
   the paths that side added, scored with git's similarity idea —
   `200 * common / (lines_a + lines_b)` over the line-level LCS,
   identical contents a flat 100, threshold 50 (git's default) — and
   paired one-to-one, strongest candidate first, ties by name. The
   engine (`src/Renames.cpp`) is store-agnostic: two candidate lists
   in, rename pairs out. Past the same 16M-cell ceiling diff uses, only
   exact copies pair. A pair is dropped when the other side still holds
   both the old and the new name — that is the other side's own
   independent add, and merging through the rename would swallow its
   copy; the case falls back to the plain per-path conflict instead.
3. **Per-path resolution** over base/ours/theirs snapshots, comparing
   object hashes first (equal hashes mean equal bytes):
   - ours == theirs, or theirs == base, or ours == base → the surviving
     side wins;
   - a deletion of a path nobody edited applies; a deletion against an
     edit is a conflict with the edited version left in the tree
     (`deleted by us` / `deleted by them`);
   - both sides edited differently → line-level three-way merge
     (`src/Merge.cpp`), built on the same LCS engine as `diff`.

   Renamed paths skip this loop and resolve through their pair:
   the other side's edit follows the rename — a full three-way merge
   against the old path's base content, written to the new name, silent
   when only one side really touched the file. Both sides renaming to
   the same new name is just that merge; to different names is a
   `rename/rename` conflict with both versions left in the tree and in
   the index; a rename against a deletion of the old name is a
   `rename/delete` conflict, the surviving version left in the tree.
4. **The textual merge.** Each side's diff is cut into edit regions
   (hunk context stripped, runs of unchanged lines split regions apart).
   Regions that do not touch apply cleanly — edits separated by at least
   one unchanged base line never conflict. Touching regions become one
   conflict cluster each, printed as git's markers:

```
<<<<<<< HEAD
ours
=======
theirs
>>>>>>> <branch>
```

Identical edits on both sides apply once, not twice. Add/add over an
empty base has two insertions at the same point, so it always conflicts.
Past the diff's cell budget the tool hands back a whole-file conflict
rather than guessing.

5. **Verdict.** A clean merge stages the result and commits it right
   away as `Merge branch '<branch>'` with both parents. A conflicted
   merge writes `MERGE_HEAD` (the target tip) and `conflicts` (one
   `<kind> <path>` per line), leaves conflicted files with markers on
   disk, and exits 1. `status` shows the unmerged paths; `add` or `rm`
   marks a path resolved; when the list is empty, `commit` records the
   two-parent merge commit and clears the state. `merge --abort` restores
   the pre-merge tree instead — refusing first if the tree carries
   changes unrelated to the merge, so nothing unrelated is discarded.

## Revert

`mygit revert <rev>` writes no new on-disk format — it is the merge
loop with roles remapped (base = the commit being undone, ours = HEAD,
theirs = that commit's parent), reusing `merging::three_way()` and the
same object store. A clean reversal rewrites only the affected files,
restages the index, and commits `Revert "<msg>"` as an ordinary
single-parent commit; the auto-commit skips hooks like the merge commit
does. A conflicted reversal leaves markers in the files and writes the
shared `conflicts` file — `status` shows the same `Unmerged paths:`
section, `add`/`rm` resolve entries, and `commit` (now guarding every
unresolved conflict, merge or revert) refuses until the list is empty.
For a merge commit, `-m 1` or `-m 2` picks the parent line; refusing
without it and rejecting `-m` on a non-merge matches git.

## Cherry-pick

`mygit cherry-pick <rev>` is the same merge loop with the roles remapped
the other way (base = the picked commit's parent, ours = HEAD, theirs =
the picked commit), so exactly that commit's edits land on top of the
current tree. Paths the commit never touched keep whatever HEAD carries —
the `base == theirs` guard means a file HEAD never saw is out of scope,
not "deleted". A clean pick stages the result and auto-commits hook-free
as `<original message> (cherry picked from <hash>)` — git's provenance
trailer, flattened to the single line this commit format holds. A
conflicted pick writes the shared `conflicts` file plus one new piece of
state, `.mygit/CHERRY_PICK_HEAD` (the picked commit id): `status` reports
it (`You are currently cherry-picking commit <hash>.`), the resolution
flow is the revert's — `add`/`rm` each path, then `commit -m` a
single-parent commit, which clears the marker — and `cherry-pick --abort`
restores the pre-pick tree and removes the marker, refusing first when
the tree carries changes the pick did not put there. A merge commit is
picked through `-m 1`/`-m 2` like revert; `clone` leaves the marker
behind with the rest of the runtime state.

## Stash

`mygit stash` parks the tracked working tree and resets to HEAD in one
step. Each entry is a real commit object — parent = HEAD at save time,
message `WIP on <branch>: <hash> <subject>`, tree = the exact working
tree content — stored in `commits/` like any other commit. The stack of
ids lives in `.mygit/stash`, one line per entry, newest first; because
stash commits are unreachable from HEAD, `log` never shows them.

Popping reuses the merge engine with a different base/ours/theirs
triple: base = the stash's parent snapshot, ours = the current working
tree, theirs = the parked tree. A tree that moved since the stash
therefore auto-merges (`Auto-merging <path>`), touching edits leave
git's own stash-pop markers (`<<<<<<< Updated upstream` /
`>>>>>>> Stashed changes`), a conflicted pop exits 1 and keeps the
entry, and an untracked file in the way refuses the whole pop before
anything is written. Two plain trades from git's richer model: staged
and unstaged edits park together as one snapshot, and popped changes
come back unstaged.

## Remotes

Two repositories talk over filesystem paths. The table in `.mygit/remotes`
holds one `name<TAB>path` pair per line, written by `remote add` and read
fresh on every transport command, which re-validates that the path still
holds a `.mygit/` store.

Fetched branch tips land in `refs/remotes/<remote>/<branch>` — the same
one-file-per-ref model as branches, in a namespace `branch` never walks.
`fetch` with no argument fetches every configured remote; `fetch` of a
settled remote prints nothing (git prints nothing there too).

Transports copy whole loose files, never diffs: `push` walks the local DAG
from the branch tip and stops wherever the remote's `commits/` already
holds the id, `fetch` walks the remote's DAG (reading its commit records in
place, without copying first) and stops wherever the local `commits/` holds
it. Both directions copy the commit record plus every object its tree
references, skipping objects the destination already has — the flat
content-addressed store makes "already has it" a single `stat`.

Pushing a branch the remote has checked out behaves like git's
`receive.denyCurrentBranch=updateInstead`: the push refuses while the
remote's index does not match its HEAD tree or a touched path carries
uncommitted edits, then materializes the pushed tree on the remote's disk
and rewrites its `index` to match, so the other checkout never goes stale.
The remote's ref is written only after the objects land and the guard
passes.

## Commits

A commit is a text file in `.mygit/commits/`, named by its id:

```
<parent id, empty for the first commit>
[<second parent id>]      (merge commits only, since 1.5)
<ISO-8601 timestamp, microsecond precision>
<message>
--FILES--
<object hash> <path>   (repeated per file; hash first since 1.17,
                        so paths hold spaces — pre-1.17 records are
                        path-first and read by shape)
```

The commit id is `sha256(parent + second parent + message + timestamp +
every path/hash pair)`. The loader tells a parent line from the timestamp
by shape — ids are 64 lowercase hex characters, the ISO date always
carries `-` — so records written before 1.5 (one parent line) read
unchanged, and with an empty second parent the id input is byte-identical
to the old one, keeping old histories' ids stable. The FILES pair lines
read the same way: a record written before 1.17 is path-first, one
written since is hash-first, and the shape decides per line. A path that
is itself hash-shaped (a file literally named like a 64-hex string) fits
both readings, and object existence breaks the tie — a real hash names
an object that exists, a file named like a hash does not. A line that
fits neither shape marks a corrupt record, which reads as a missing
commit rather than a wrong history. Consequences worth knowing:

- committing the exact same snapshot twice collapses onto the same id
  instead of forking the history
- ids include a microsecond timestamp, so a collision needs identical
  parents, message and tree inside one microsecond — the window reported
  in issue #6 was a whole second wide and is now effectively closed
- parents form a graph: every commit points at one parent, merge commits
  point at two, and `log`, `is_ancestor()` and the merge-base finder all
  walk every edge with a visited set so diamonds cannot loop or duplicate

## Checkout

`checkout` resolves the argument in a fixed order — branch name, then tag,
then a commit id (full or unique prefix, or HEAD) — refuses when tracked
files have unstaged edits, then rewrites every file listed in the target
commit from the object store, deletes tracked files that appeared after the
target commit, and moves HEAD. The guard is deliberately blunt: it checks
the whole index rather than diffing per file, so it sometimes refuses a
switch git would allow. Overwriting less is cheaper to reason about than
recovering lost edits — there is no stash.

`restore <file>` is the targeted version of the same machinery: rewrite one
file from HEAD, touch nothing else.

## Ignore

`.mygitignore` sits next to `.mygit/`, one pattern per line, `#` comments.
A pattern without a slash matches any path component (`*.log` catches
`build/debug.log`); a pattern with a slash is anchored to the repository
root (`docs/*.md`); a trailing slash marks a directory, and everything
under it is ignored too. `*` spans one component (it does not cross `/`),
`?` matches one. The matcher is ~40 lines in `MyGit.cpp`, no `fnmatch` —
keeping it visible means the behavior is auditable and identical on
Windows.

`add` refuses ignored paths with a note instead of staging them quietly,
and the untracked section of `status` filters them out the same way.

## Diff

`diff` compares snapshots line-by-line over a longest-common-subsequence
table: context lines get a space prefix, removals `-`, additions `+`.
With no ref named, unstaged mode compares the index with the working
tree and `--staged` compares HEAD with the index. One ref compares that
snapshot (resolved through the same `resolve_target` machinery merge
uses: branch, tag, remote-tracking ref or commit id, full or prefix)
with the working tree — or with the index under `--staged`; the tracked
set there is the union of the ref's tree and the index, so a deletion
on disk shows. Two refs compare the two snapshots directly (the
`--staged` combination is refused up front: it already names its second
snapshot). Any ref-named comparison prints one header line naming both
sides and their short hashes before the per-file blocks. Edits are
grouped git-style: each hunk
carries a `@@ -a,b +c,d @@` header, keeps three unchanged lines of
context, and hunks merge when their context would touch. Files whose
line counts multiply past the table budget get a notice instead of a
stall. Colors (red removals, green additions, cyan headers) appear only
when stdout is a terminal.

## Log

`log` walks from HEAD — or from whatever revision the caller names, the
same `resolve_target` set diff and merge accept — collecting every
commit reachable over both parent edges of each merge commit (a visited
set keeps diamond histories from looping), then sorts newest first by
ISO timestamp with the commit id breaking ties. A positive `-n N` caps
the printout after the sort, so it always shows the newest N of the
walked history; `--max-count` is an alias. A second starting ref is
refused: the walk covers one history at a time.

## Blame

`blame` answers "which commit last touched each line" by threading every
line of the file downward through history. The walk collects every commit
reachable from the revision into children-before-parents order (post-order
DFS over the parent edges, reversed), so each commit is visited exactly
once with its complete set of still-unknown lines — no reliance on
timestamps sorting topologically. At each visit a line diff against each
parent splits the set: lines the parent already carries keep traveling
(re-indexed into the parent's blob by the LCS ops), lines no parent
carries retire and are credited to the current commit. Merge commits
split their pending set across both parents — first parent wins a line
both sides carry — so a branch's edits credit the branch's commits and
only genuinely merge-introduced lines (conflict resolutions) belong to
the merge commit. Two guard rails: identical blobs pass the whole set
through untouched (an empty op list must not read as "nothing shared"),
and the same 16M-cell ceiling diff uses degrades a too-large edge to
"this commit rewrote the file". Output is
`<hash7> (<date> <minute>) <n>) <line>`, with the line-number column
right-aligned to the widest number and hashes painted like `log`'s;
blame always reports committed content, and a working tree that drifted
gets a stderr note rather than polluted stdout. The engine
(`include/Blame.hpp`, `src/Blame.cpp`) is store-agnostic: it reads
commits and blobs through two callbacks, like the diffing and merging
engines before it.

## Grep

`grep` answers "where does this string live now?" with a deliberately
plain engine: a fixed-string substring match (`std::string::find`, never a
regex) over the bytes of every tracked file. The index decides what
"tracked" means — the walk is a `load_index()` iteration, already sorted
by `std::map`, so ignored and untracked paths are out of the picture by
construction and output order is stable across platforms. The working
tree is what gets read: a path missing from disk (its deletion not staged
yet) has no bytes to search and is skipped without a word. Lines are
numbered exactly like the diff engine splits them: on `'\n'`, no phantom
line after a trailing newline, a final unterminated chunk still counts,
1-based. Every occurrence inside one line collapses to one reported line,
so a line prints once however many times the needle repeats. A file
holding a NUL byte anywhere counts as binary: when the bytes contain the
needle the whole file gets a single `Binary file <path> matches` verdict
instead of an opaque dump. The optional second argument is a literal path
prefix — a path is searched when it starts with it, and a path shorter
than the prefix cannot start with it. The exit code is the contract for
scripts: 0 when anything matched (a binary verdict counts), 1 when the
walk came back empty; an empty pattern is refused before the walk, since
it would match every line. Colors follow the house rule — cyan path,
yellow line number, bold needle when stdout is a terminal, plain
`path:line:text` in pipes — so the uncolored shape stays
machine-readable. The engine (`include/Grep.hpp`, `src/Grep.cpp`) needs
no callbacks: it is a pure function over bytes, and the command layer is
guards plus the index walk.

## Hooks

`init` creates an empty `hooks/` directory. When `.mygit/hooks/pre-commit`
exists, `mygit commit` runs it after the staging checks and before any
state is written: exit 0 lets the commit through, anything else refuses
it (the hook's own output is all the user sees, like git). On POSIX the
file must carry the executable bit — an existing but non-executable
pre-commit refuses the commit with git's `cannot run` wording; on
Windows the hook runs through `sh` like Git for Windows does, and a
missing `sh` refuses the commit rather than failing silently.
`post-commit` fires after a successful commit and its exit code is
ignored. Hooks run for explicit commits only: the auto-commit a clean
merge creates bypasses them (as `git merge` does), and stash entries are
written straight to the object store without passing the gate.

## History of the hash

- v1.0 used `std::hash` — implementation defined, which broke the whole
  idea of a portable content store
- v1.1 used 64-bit FNV-1a — stable across machines, but only accident-proof
- v1.2 uses SHA-256, implemented by hand in `src/SHA256.cpp` so the
  project keeps its zero-dependency promise

## Sharp edges

- merge finds one base and one replacement per region: no rename
  detection, no octopus merges, and edits that touch (no unchanged base
  line between them) conflict even when they would not overlap
- add/add over an empty base always conflicts; there is no two-way
  content merge for files with no common history
- there is no author field; commits are anonymous
- the whole index and diff tables live in memory during a command
