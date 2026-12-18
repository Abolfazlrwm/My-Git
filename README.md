<div align="center">

# MyGit

**A from-scratch, local-first version control system in modern C++17.**

Build a mental model of Git by using a real command-line tool: content-addressed
SHA-256 objects, branches, history, diffs, three-way merges and conflict
resolution — implemented without external libraries.

[![CI](https://img.shields.io/github/actions/workflow/status/Abolfazlrwm/My-Git/ci.yml?branch=main&label=CI&labelColor=1a1b26)](https://github.com/Abolfazlrwm/My-Git/actions)
[![Release](https://img.shields.io/github/v/release/Abolfazlrwm/My-Git?label=release&labelColor=1a1b26)](https://github.com/Abolfazlrwm/My-Git/releases)
[![C++17](https://img.shields.io/badge/C%2B%2B-17-00599C?style=flat&logo=cplusplus&labelColor=1a1b26)](https://en.cppreference.com)
[![License: MIT](https://img.shields.io/badge/License-MIT-3fb950?style=flat&labelColor=1a1b26)](LICENSE)

</div>

<p align="center">
  <img src="assets/terminal-demo.png" alt="MyGit running in a terminal" width="92%">
</p>

MyGit covers the everyday version-control workflow — `init`, `add`, `commit`,
`status`, `diff`, `log`, branches, tags, `merge`, `revert`,
`cherry-pick`, `stash` and local-path remotes. Its merge engine supports
three-way merging, rename detection and Git-style conflict markers. It also
includes commit hooks, shell completion and support for file paths containing
spaces.

**Scope, by design:** MyGit is an educational implementation, not a Git
replacement. Repositories can be cloned and synchronized through local
filesystem paths; network transport and packfiles are not implemented. The
core is written from scratch in C++17, including SHA-256, line diffing and
three-way merge logic.

**Why a three-way merge can stop:** start from the same second line, `2`.
One branch replaces it with `MASTER`, the other with `RIVAL`. Neither kept
the base, so the merge leaves conflict markers and reports an unmerged path.
Committing before resolution is refused. [See the exact fixture](scripts/test.sh#L379-L405)
or [review the rename and merge limits](#known-limitations).

### Check a repository before backing it up

Run `mygit verify-store` in the repository root while no other MyGit command
is writing. It reads every loose file object and commit, including stash and
unreachable records. It checks SHA-256 identities, both parents of merges,
and each commit's file-object references. It exits nonzero on the first
error and never modifies the store. A clean result does **not** verify the
index, refs, working tree, or that a backup contains the intended branch.
It is not a safety check for repositories from untrusted sources.

## Contents

- [Build](#build)
- [Usage](#usage)
- [Commands](#commands)
- [How it works](#how-it-works)
- [Benchmarks](#benchmarks)
- [Known limitations](#known-limitations)
- [Documentation](#documentation)
- [Shell completion](#shell-completion)
- [Tests](#tests)
- [Contributing](#contributing)
- [License](#license)

## Build

With make (incremental, recommended):

```bash
make
make test        # builds and runs the end-to-end suite
```

Or straight with the compiler, if you prefer:

```bash
g++ -std=c++17 -Wall -Wextra -Wpedantic src/*.cpp -I include -o mygit
```

Any compiler with C++17 support works — `<filesystem>` is the only "modern"
requirement. CI builds and tests it with gcc and clang on Linux, clang on
macOS, MinGW g++ and MSVC on Windows, and cross-compiles an arm64 Android
binary with the NDK (linked against the system bionic only, so it runs on
stock Android 8+ and in Termux with nothing else installed). Prebuilt
binaries for all four land on every release page.

## Usage

```bash
$ mygit init
Initialized empty MyGit repository in .mygit/

$ mygit add README.md app.cpp          # one or more files
Staged file: README.md
Staged file: app.cpp
$ mygit commit -m "first snapshot"
[master 50f31c8] first snapshot - 2 files, 81 bytes

# edit app.cpp, then look at what changed before staging it
$ mygit diff
diff -- app.cpp
@@ -1,3 +1,3 @@
-void run() { return 0; }
+void run() { return logit(), 0; }
 void logit() {}
 int main() { return run(); }

$ mygit add app.cpp
Staged file: app.cpp
$ mygit commit -m "handle empty args"
[master 66c9838] handle empty args - 2 files, 90 bytes

$ mygit log --oneline
* 66c9838 handle empty args
* 50f31c8 first snapshot

# stage the next edit, then branch off to land it there
$ mygit add app.cpp
Staged file: app.cpp
$ mygit checkout -b json-support
Switched to a new branch 'json-support'
$ mygit commit -m "main takes argv"
[json-support 9125f77] main takes argv - 2 files, 111 bytes

# meanwhile master moves on too - the histories diverge
$ mygit checkout master
Switched to branch 'master'
$ mygit add app.cpp
Staged file: app.cpp
$ mygit commit -m "run calls logit"
[master cf43109] run calls logit - 2 files, 90 bytes

# diverged edits in separated regions resolve automatically
$ mygit merge json-support
Auto-merging app.cpp
Merge made by the three-way merge.
[master aab4c7c] Merge branch 'json-support' - 2 files, 111 bytes

$ mygit tag v0.1
Created tag 'v0.1' at aab4c7c
$ mygit status
On branch master
nothing to commit, working tree clean

# cap the log to the newest commits, from HEAD or from any ref
$ mygit log --oneline -n 1
* aab4c7c Merge branch 'json-support'
$ mygit log --oneline -n 2 json-support
* 9125f77 main takes argv
* 66c9838 handle empty args

# compare any two snapshots - branches, tags and commit ids all speak
$ mygit diff v0.1 json-support
diff between 'v0.1' (aab4c7c) and 'json-support' (9125f77)
diff -- app.cpp
@@ -1,3 +1,3 @@
-void run() { logit(); return 0; }
+void run() { return logit(), 0; }
 void logit() {}
 int main(int argc, char **argv) { return run(); }
```

`mygit help` prints the full command list.

## Commands

| Command | What it does |
| --- | --- |
| `init` | create `.mygit/` in the current directory |
| `clone <src> [dst]` | copy an existing repository across local paths: store verbatim, HEAD's tree materialized, runtime state stays behind |
| `add <path>...` | stage files; a directory stages everything under it, `.` stages all, `-A`/`--all` alias `.` (`.mygitignore` respected) |
| `commit -m <msg>` | snapshot the staging area |
| `log [--oneline] [-n N] [ref]` | walk the commit chain, newest first, from HEAD or from any branch/tag/remote-tracking ref/commit id; `-n N` caps the printout to the newest N after the sort |
| `diff [--staged] [ref] [ref]` | git-style line diff with `@@` hunk headers: no ref compares tree vs index or index vs HEAD, one ref compares that snapshot to the working tree (or the index with `--staged`), two refs compare the two snapshots directly |
| `blame <file> [rev]` | who last touched each line of the committed file; merges credit the branch commits, an optional branch/tag/commit looks back in time |
| `status` | staged, unstaged and untracked changes |
| `branch [name]` | list branches, or create one; `-d`/`-D` delete |
| `checkout <name>` | switch to a branch, tag or remote-tracking ref (`origin/master`), or detach at a commit |
| `checkout -b <name>` | create a branch at HEAD and switch to it in one step |
| `merge <ref>` | merge a branch, tag, remote-tracking ref or commit id; three-way when histories diverge, fast-forward otherwise; renames detected on both sides; clean results auto-commit with two parents, named `Merge branch/tag/remote-tracking branch/commit` by kind |
| `merge --abort` | back out of a conflicted merge, restoring the pre-merge tree |
| `revert <hash\|tag>` | commit the inverse of one change: the commit's own edits get unwound on top of the current tree through the same three-way merge; clean reversals auto-commit as `Revert "<msg>"` with a single parent |
| `revert -m 1 <hash>` | revert a merge commit: `-m 1` (or `-m 2`) picks which parent line to keep |
| `cherry-pick <hash\|tag>` | reapply one commit's change on top of HEAD through the same three-way merge; clean picks auto-commit under the original message with a `(cherry picked from <hash>)` trailer |
| `cherry-pick -m 1 <hash>` | pick a merge commit: `-m 1` (or `-m 2`) picks which parent line to take |
| `cherry-pick --abort` | back out of a conflicted pick, restoring the pre-pick tree |
| `grep <pattern> [prefix]` | literal substring search over every tracked file in the working tree; hits print as `path:line:text`, a binary file is named once, and nothing found exits 1 |
| `tag [name [hash]]` | list tags, or tag a commit; `tag -d <name>` deletes one |
| `remote add <name> <path>` | register a local repository as a remote; the path must hold a real `.mygit/` store, checked at add time |
| `remote [-v]` | list configured remotes, `-v` with their paths |
| `remote remove <name>` | forget a remote and delete the tracking refs it owned |
| `push <remote> [ref]` | move a branch or tag out: objects copied first, the remote's ref fast-forwards only; `--force` overwrites loudly; a checked-out remote branch follows the push like git's `updateInstead` |
| `fetch [remote]` | copy the remote's objects in and record its branch tips under `refs/remotes/<remote>/<branch>`; the working tree never moves; no argument fetches every configured remote |
| `pull <remote> [branch]` | fetch, then merge the remote branch into HEAD: behind fast-forwards, diverged auto-merges, touching edits conflict |
| `cat-file <hash>` | dump a raw object or commit record (plumbing) |
| `restore <file>` | discard unstaged edits, back to HEAD's content |
| `restore --staged <file>` | unstage: the index entry goes back to HEAD's version (a newly staged file becomes untracked again); the working tree never moves |
| `rm [--cached] <file>` | remove a file, staging the deletion |
| `stash` | park tracked changes and reset to HEAD; `stash list`, `pop`/`apply` and `drop` manage the stack |
| `show <hash|tag>` | inspect one commit, with file sizes |
| `version` | print the version |

Checkout refuses to run over unstaged changes, `rm` refuses when the file
differs from the index, `restore --staged` refuses on an unresolved merge
conflict, merges refuse over a dirty tree, and diverged
histories with no common ancestor are refused as unrelated — the tool
would rather stop than quietly destroy work. `revert` refuses over a
dirty tree too, refuses to undo a merge commit without `-m`, and when its
reversal touches an edit HEAD made afterwards it leaves the same git-style
markers and `Unmerged paths:` section a conflicted merge does — resolved
the same way (`add` each file, then commit; the reversal commit has a
single parent, so there is no merge state to clean up). `cherry-pick <hash>`
is revert's mirror: instead of unwinding a change it reapplies one — the
base is the commit's parent, theirs is the commit itself, so exactly that
commit's edits land on top of the current tree. A clean pick auto-commits
hook-free under the original message with a `(cherry picked from <hash>)`
trailer (git's provenance note, flattened to the one line this commit
format holds); touching edits leave the same markers and an honest report,
and `status` announces the state (`You are currently cherry-picking commit
<hash>.`) until every path is staged and concluded with 'mygit commit -m'
— or backed out with `cherry-pick --abort`, which restores the pre-pick
tree and refuses when unrelated work would be lost. `mygit stash` is the way out
of that guard: park tracked changes, merge or pull a branch, then pop the
changes back — the pop reuses the merge engine, so a tree that moved since
the stash auto-merges and touching edits conflict honestly. Repositories
also talk to each other: `push` copies the missing objects and moves the
remote's ref, fast-forward only — a non-fast-forward or unverifiable push
refuses with the fetch-first guidance, and `--force` overwrites loudly —
while a push to the branch a remote has checked out refuses until that
checkout is clean, then syncs its tree and index so nothing goes stale
(the local-remote reading of git's `receive.denyCurrentBranch=
updateInstead`). `fetch` brings objects and branch tips into
`.mygit/refs/remotes/<remote>/<branch>` without touching the working
tree, and `pull` is fetch plus the merge engine: a branch that is behind
fast-forwards, diverged histories auto-merge as `Merge branch
'<remote>/<branch>'`, and touching edits leave the familiar markers with
the tracking ref as the theirs label. Diffs render
git-style: cyan
`@@` hunk headers, red removals, green additions. `blame <file>` prints
every line with the commit that last touched it (`hash (date) n) line`),
and it reads merges the way the merge engine built them: a branch's edits
keep that branch's commits as their authors, untouched lines stay with
their original commit, and only conflict resolutions credit the merge
itself; an optional branch, tag or commit blames history as it stood
there. `grep <pattern>` walks the index, so ignored and untracked bytes are
never searched, prints every hit as `path:line:text` (path in cyan, the line
number in yellow, the match itself bold — off in pipes like every color
here), names a binary file once instead of dumping it, and exits 1 when
nothing matched so scripts can branch on it. Merging diverged branches
leaves `<<<<<<< HEAD ... ======= ... >>>>>>> branch` markers around each
conflicting cluster, an `Unmerged paths:` section in `status`, and a
nonzero exit until every path is staged with `add` (or removed with `rm`);
`merge --abort` backs out cleanly. Every explicit commit passes through
`.mygit/hooks/pre-commit` first — a nonzero exit vetoes the commit — and
`.mygit/hooks/post-commit` runs after a success; the auto-commit a clean
merge creates skips the gate, like git. Colors appear when stdout is a
terminal
and stay off in pipes; `MYGIT_COLOR=always|never` overrides.

## How it works

Everything lives inside `.mygit/`, all of it plain text:

```
.mygit/
├── objects/     # file contents, named by their SHA-256
├── commits/     # one text file per commit
├── refs/heads/  # one file per branch, holding its tip commit id
├── refs/remotes/ # fetched remote branch tips: <remote>/<branch>
├── hooks/       # executable scripts: pre-commit gates, post-commit observes
├── tags/        # one file per tag, holding the tagged commit id
├── remotes      # the remote table: name<TAB>path per line
├── index        # staging area: path -> object hash
└── HEAD         # "ref: refs/heads/<branch>", or a commit id when detached
```

- **Object store.** `add` writes a file's bytes to `objects/` under the
  SHA-256 of its content — implemented by hand in `src/SHA256.cpp`, since
  the point of the project is understanding these layers. Two files with
  identical content share one object, and re-adding an unchanged file lands
  on the same name again.
- **Commits.** A commit is a small text file: parent id, timestamp, message,
  and the list of files it snapshots. The commit id is a SHA-256 of the
  parent, message, timestamp and contents, so committing the exact same
  snapshot twice collapses onto the same id instead of duplicating history.
- **Refs.** A branch is a one-line file naming its tip commit. HEAD usually
  contains `ref: refs/heads/master`; checking out a hash or a tag writes the
  id straight into HEAD instead (detached), which is what the branch
  protections hinge on: commits land on the ref, detaches don't move it.
- **Merge.** Fast-forward when one side is an ancestor of the other; a
  real three-way merge when histories diverged. The merge base — the
  closest commit reachable from both tips — is found by walking every
  parent edge, so it works through earlier merge commits. Renames are
  detected per side (a path that side deleted paired with a path that
  side added at 50% line similarity, one-to-one, strongest first) and
  the other side's edits follow the file into its new name. Per file:
  one-sided edits and deletions apply, separated edits combine through a
  line-level three-way merge built on the same LCS engine as `diff`, and
  touching edits leave git-style conflict markers until you resolve them
  (`add`) or back out (`merge --abort`). Rename/rename and rename/delete
  land as their own conflict kinds, both versions left in the tree. A
  clean merge commits itself as `Merge branch '<name>'` with two
  parents.
- **Revert.** An inverse commit, built on the same engine with its roles
  remapped: the base is the commit being undone, ours is HEAD, theirs is
  that commit's parent — so exactly that commit's edits get unwound on
  top of the current tree, never the whole file. For a merge commit,
  `-m` picks the parent line (the other parent's contribution unwinds);
  git's refusal without it is kept. Clean reversals auto-commit as
  `Revert "<msg>"` (hook-free, like the merge commit); touching edits
  leave markers and the shared conflicts file, and the resolution commit
  is single-parent — no merge-state files involved.
- **Cherry-pick.** The same engine with the roles remapped the other
  way: the base is the picked commit's parent, theirs is the picked
  commit — exactly that commit's edits land on top of HEAD, and paths
  the commit never touched keep whatever HEAD carries (a file HEAD
  never saw is not "deleted", it is simply out of scope). A merge commit
  is picked through `-m`, same as revert. A clean pick auto-commits
  hook-free under the original message with a `(cherry picked from
  <hash>)` trailer; touching edits leave markers, the shared conflicts
  file and a `.mygit/CHERRY_PICK_HEAD` marker that `status` reports and
  `cherry-pick --abort` consumes — the abort restores the pre-pick tree
  and refuses when the tree carries work the pick did not put there.
  The resolution commit is single-parent; clone leaves the marker
  behind, like every other piece of runtime state.
- **Remotes.** Repositories talk to each other over filesystem paths —
  no network transport, no packing: objects travel as loose files,
  exactly like clone moves them. `push` walks the history the remote
  lacks (stopping wherever the remote already holds a commit), copies
  those records and objects, and moves the remote's ref last so a push
  that dies halfway leaves the old tip intact. Branch pushes are
  fast-forward only, checked by walking ancestry; a remote tip the local
  store cannot see refuses with fetch-first guidance rather than a guess,
  and `--force` overwrites while saying so. When the remote has the
  branch checked out, the push additionally refuses until that checkout
  is clean — index matching its HEAD, no uncommitted edits on any path
  the push would touch — then materializes the pushed tree on its disk
  and rewrites its index, the updateInstead contract. `fetch` walks the
  remote's history the other way, records its branch tips under
  `refs/remotes/<remote>/<branch>` and never touches the working tree;
  `pull` is fetch plus `merge_commit`, the parameterized machinery
  `mygit merge` itself runs, so a pulled tip merges exactly like a local
  branch would.
- **Checkout.** Rewrites working files from the stored objects and moves
  HEAD. Files that appeared after the target commit are removed, so the
  tree stays faithful to what was actually committed. Repositories created
  before 1.3 (a bare commit id in HEAD) still work — they read as a
  detached HEAD.

After a few commits, open `.mygit/` in an editor — everything is readable.
The full formats are documented in [docs/INTERNALS.md](docs/INTERNALS.md),
including the history of the hash function across releases.

## Benchmarks

Everyday operations are measured with a reproducible harness
([`scripts/benchmark.py`](scripts/benchmark.py)): nine scenarios over a
deterministic 300-file tree, five fresh repositories per scenario, medians
reported, with the identical workload on real git as a same-machine
reference. The short version: the daily loop runs in well under a quarter
of a second at that size; the one structural gap is re-staging an unchanged
tree, because every `add` re-hashes its files and rewrites the index per
file. Methodology, full tables and honest interpretation live in
[docs/BENCHMARKS.md](docs/BENCHMARKS.md).

## Known limitations

Saying this up front, since it is a learning project:

- Merge resolves one base and one replacement per region: no octopus
  merges, and edits with no unchanged line between them conflict even
  when they would not overlap. Add/add over an empty base always
  conflicts. Rename detection is deliberately small: it pairs a deleted
  path with an added one at 50% line similarity or better, one rename
  per side, and a target the other side still holds under both names
  falls back to a plain conflict rather than risking a swallowed copy.
- Remotes are filesystem paths: no network transport, no packing —
  objects travel as loose files, so a push copies every missing object
  byte for byte. One ref moves per push (no refspecs, no `--all`) and
  fetch brings the remote's branches but not its tags.
- `cherry-pick` walks paths, not renames — like `revert`: a picked commit
  that renamed a file lands as a delete of the old name plus an add of
  the new one, and a merge commit is picked through `-m` by taking one
  parent line as the base (the other parent's whole contribution rides
  along, which is the honest reading of that line). Only one commit is
  picked at a time — no ranges, no sequences.
- Commit ids fold in a microsecond timestamp: two commits that share
  parents, message and tree inside the same microsecond would collapse into
  one id — unreachable in practice, but the model allows it.
- Stash keeps one snapshot per entry: staged and unstaged edits park
  together, popped changes come back unstaged, and there is no
  `stash@{n}` indexing — only the newest entry pops.
- Empty directories are never tracked; the index only knows files.
- The diff and index tables are in-memory; huge files will hurt.
- Blame reports committed content (HEAD's or an explicit revision's),
  never the working tree — a drifted file gets a stderr note pointing at
  `diff`. It aligns bytes, not renames: a copied file blames the commit
  that wrote the copy, and past the same size ceiling diff uses, a
  parent edge degrades to "this commit rewrote the file".

- `grep` searches the tracked working tree, through the index: committed
  revisions and the staged snapshot are out of reach, and a tracked file
  missing from disk is skipped rather than searched in HEAD.

Things I'd like to get to eventually live in the
[open issues](https://github.com/Abolfazlrwm/My-Git/issues) — the
shortlist currently has copy detection in blame.

## Documentation

| Document | Contents |
| --- | --- |
| [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) | how the code is organized, command flows, Mermaid diagrams |
| [docs/INTERNALS.md](docs/INTERNALS.md) | the exact on-disk formats of `.mygit/` |
| [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md) | build, test conventions, adding a command, release process |
| [docs/CONFIGURATION.md](docs/CONFIGURATION.md) | `MYGIT_COLOR`, `.mygitignore` syntax, completion |
| [docs/FAQ.md](docs/FAQ.md) | design decisions and common questions |
| [docs/BENCHMARKS.md](docs/BENCHMARKS.md) | measured numbers against git, methodology |

## Shell completion

`completion/mygit.bash` adds tab completion for commands, flags and local
branch names:

```bash
source completion/mygit.bash   # or drop it into
                               # ~/.local/share/bash-completion/completions/mygit
```

## Tests

`scripts/test.sh` runs 688 end-to-end checks in a throwaway directory — the
happy path (init, clone, add, commit, diff, show, log, blame, branch, merge,
revert, cherry-pick, grep, tag, restore, checkout, cat-file, remote, push,
fetch, pull) plus the error paths (double init, missing
files, unknown hashes, dirty checkouts, conflicted merges, forced deletions,
bad clone sources, empty and fully-ignored directories, unstaging),
exit-code assertions, so refusals are visible to scripts, not just
printed, pinning tests for the diff hunk grouping, the real SGR color
codes, the ISO commit dates, the same-second commit collision, the
three-way merge: auto-resolved edits, conflict markers, resolution and
abort semantics, two-parent history and the dirty-tree guard, and blame:
merge attribution on both sides, conflict resolutions credited to the
merge commit, older revisions by hash and tag, and the drift note
landing on stderr only, and revert: add/delete/edit reversals including
over an independent later edit, the conflict flow through `add` + a
single-parent `commit -m`, `-m 1`/`-m 2` on a merge commit, and every
guard (dirty tree, bad revision, `-m` on a non-merge, the double revert
that has nothing left to undo), and grep: `path:line:text` hits with
per-line numbers, spaced and mid-line literals, the binary verdict named
once with its bytes hidden, path-prefix filtering, untracked, ignored and
disk-missing files never searched, pre-commit searching, both exit codes
and every guard, and cherry-pick: a clean pick landing exactly the picked
edit on top of independent branch work, add and delete picks, the
nothing-to-pick verdict for already-carried changes, a merge commit
refusing without `-m` and picked through `-m 1`/`-m 2` with the other
parent's work following, the conflict flow (markers, the `Unmerged paths:`
section, `status` naming the pick, commit refused until resolved), the
single-parent resolution commit leaving no state behind, `--abort`
restoring the pre-pick tree and refusing when nothing is in progress,
and every guard (dirty tree, bad revision, `-m` on a non-merge). Since
1.18 the suite also pins the review surfaces: every `diff` mode (two refs,
a ref against the working tree, a ref against the index, reversed sides,
identical snapshots, commit-prefix and tag sides, and the `--staged`-with-
two-refs and three-ref refusals) and every `log` surface (`-n` capping in
both forms, a branch, a bare commit id and a tag as the walk start, and
the bad-revision, missing-number, non-positive and two-starting-refs
refusals). One
check computes the expected SHA-256 independently of the tool
(coreutils `sha256sum`, or `shasum`/`openssl` where that doesn't exist) and
verifies the object store actually named the object that way:

```bash
make test
# or
g++ -std=c++17 src/*.cpp -I include -o mygit && bash scripts/test.sh ./mygit
```

CI runs the same suite with gcc and clang on Linux, clang on macOS, and
MinGW g++ plus an MSVC compile check on Windows, on every push. A sixth
job rebuilds with AddressSanitizer + UndefinedBehaviorSanitizer and runs
the whole suite again, so a memory bug in any supported flow fails CI
rather than a user's terminal.

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md). Small fixes, docs and test additions
are the easiest place to start. If in doubt, open an issue first. Releases
are tagged `v*`; CI attaches binaries for Linux, Windows, macOS and Android
to the release automatically.

## License

[MIT](LICENSE)
