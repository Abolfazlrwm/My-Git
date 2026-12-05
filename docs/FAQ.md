# FAQ

Short answers to questions this project actually gets asked. For deeper
material: [ARCHITECTURE.md](ARCHITECTURE.md) for the code,
[INTERNALS.md](INTERNALS.md) for the disk formats,
[CONFIGURATION.md](CONFIGURATION.md) for the knobs,
[BENCHMARKS.md](BENCHMARKS.md) for numbers.

## Is MyGit a git replacement?

No, and it is not trying to be. It implements the daily core loop —
init (or a local clone of an existing repository)/add/commit/log/diff/status,
branches, three-way merges with conflict
markers, tags, checkout — from scratch, in about 6,000 lines of
dependency-free C++17. No network remotes, no packfiles, no zlib (clone
works across local paths only). The
goal is understanding how a VCS works, which means owning every layer:
the SHA-256 implementation, the content-addressed store, the diff and
merge algorithms.

## Can real git read a MyGit repository?

No. The formats look similar in spirit (content-addressed objects, an
index, refs) but they are deliberately different: objects are stored
uncompressed and keyed by raw SHA-256, commit records are plain-text
line files, and the repository root is `.mygit/`, not `.git/`. The two
tools can be used *in the same working directory* without interfering —
they simply ignore each other's metadata — but neither understands the
other's history.

## Why SHA-256 instead of git's SHA-1?

Three reasons. First, SHA-1 is deprecated for content identification
(SHA-1 collision attacks are practical since 2017; git itself has moved
to SHA-256 support). Second, writing a hash function from scratch is part
of the learning exercise — FIPS 180-4 is precise enough to implement
blind, and the test suite validates every object name against the system
`sha256sum`, so a silent regression cannot pass CI. Third, 64 hex
characters give comfortable prefix resolution: the first 7–10 characters
are unambiguous in any realistic repository size.

## Why are objects stored uncompressed?

Scale. Git adds zlib and packfiles because a kernel-sized history
justifies the complexity; MyGit's target workload is small trees where a
plain file per object is faster to implement, trivially debuggable
(`cat-file` shows raw bytes) and deductible at a glance. Compression is
the first thing to reach for if the store ever becomes the bottleneck —
the benchmark harness in `scripts/benchmark.py` exists exactly to notice
that moment. Note the store is deduplicated regardless: identical content
is written once, because the file name *is* the hash of the content.

## How does merging work when branches diverge?

Like git, in three steps. First the merge base — the closest commit both
branches descend from — is found by walking every parent edge. Second,
every file is resolved against base/ours/theirs: an edit on one side only
applies cleanly, a deletion on one side of an untouched file applies, and
edits in separated regions of the same file combine automatically (the
line-level merge reuses the diff's LCS engine). Third, edits that touch
one another produce git-style conflict markers
(`<<<<<<< HEAD ... ======= ... >>>>>>> branch`), a nonzero exit, and an
`Unmerged paths:` section in `status`. You edit the file, `mygit add` it,
and `mygit commit` records the two-parent merge commit — or
`mygit merge --abort` puts the tree back the way it was. A file renamed on
one side is detected as a rename (50% line similarity, like git's default)
and the other side's edit follows it into the new name. Known limits,
stated up front: rename detection is deliberately small (one rename per
side, and a target the other side still holds under both names falls back
to a plain conflict), edits with no unchanged line
between them conflict, add/add over an empty base always conflicts, and
histories with no common ancestor are refused as unrelated. The exact
algorithms are in [INTERNALS.md](INTERNALS.md#merge).

## How do I see what a branch changed without switching to it?

`diff` takes refs. `mygit diff master feature` compares the two
snapshots directly (branches, tags, remote-tracking refs and commit ids
— full or prefix — all resolve, the same set `merge` accepts), and the
output is the same git-style hunk diff with a header line naming both
sides. One ref reaches the working tree: `mygit diff feature` shows what
would change if you took feature's snapshot now, and `mygit diff
--staged feature` compares it to the index instead. To read history,
`mygit log --oneline feature` walks the branch from its tip, and
`mygit log --oneline -n 5 master` caps the walk to the newest five
commits — flags and the starting ref combine freely, so a quick review
is one command with no checkout and no dirty-tree risk.

## Who last touched each line? How does `blame` work across merges?

`mygit blame <file>` prints every line of the committed file with the
newest commit whose version contains it: `hash (date) n) line`. History is
walked with merges understood: a line travels into whichever parent
carries it, so edits made on a branch keep that branch's commits as their
authors after the merge, untouched lines stay with their original authors,
and only lines the merge itself introduced — conflict resolutions —
credit the merge commit. An optional revision (`mygit blame file.txt
v1.2.0`, a branch name, or a hash) blames history as it stood there.
Blame reports committed content: if the file drifted on disk, a note on
stderr says so and `diff` is the tool for it. The algorithm is in
[INTERNALS.md](INTERNALS.md#blame).

## Can two repositories share history? How do `push`, `fetch` and `pull` work?

Yes, since 1.15 — over filesystem paths, in keeping with the
zero-dependency design: no network transport, no packing, objects travel
as loose files exactly like `clone` moves them. Register the other
checkout once (`mygit remote add origin ../shared`) and the two sides can
exchange work:

- `mygit push origin` copies the commits the remote's store lacks, then
  moves the remote's ref — fast-forward only, so nobody's history is
  rewritten by accident. A ref the local store cannot verify refuses with
  the fetch-first guidance; `--force` overwrites and says `(forced
  update)`. Tags push the same way and are immovable without `--force`,
  like git's convention.
- When the remote has that branch checked out, the push follows git's
  `receive.denyCurrentBranch=updateInstead`: a dirty checkout refuses (the
  message names the file carrying uncommitted edits), a clean one is
  synced — the pushed tree lands on its disk, its index is rewritten — so
  the other checkout can commit right away.
- `mygit fetch` brings objects and branch tips into
  `.mygit/refs/remotes/origin/<branch>` without touching the working tree;
  `mygit fetch` with no argument fetches every configured remote.
- `mygit pull origin` is fetch plus the merge engine, so it behaves
  exactly like `mygit merge` does locally: behind fast-forwards, diverged
  histories auto-merge with two parents, touching edits leave the familiar
  markers with `origin/master` as the theirs label, and `merge --abort`
  backs out.

Honest scope: one ref moves per push, and fetch brings branches but not
the remote's tags. A fetched tip merges through `pull` or directly —
`merge origin/master` resolves the tracking ref like any other, and every
revision-taking command (checkout, show, blame, revert, cherry-pick)
accepts the same four forms: branch, tag, remote-tracking ref, commit id.
The formats and the copying walk are in
[INTERNALS.md](INTERNALS.md#remotes).

## Where does this string live? How does `grep` decide what to search?

`mygit grep <pattern> [prefix]` is a literal, case-sensitive substring
search — no regex — over the bytes of every tracked file **in the working
tree**. "Tracked" comes from the index, so ignored and untracked files are
never searched, and a path deleted from disk (its deletion not staged yet)
is skipped rather than searched in HEAD. Hits print git-style, one line
per matching line no matter how often the pattern repeats inside it:
`path:line:text` with 1-based line numbers; a file containing a NUL byte
counts as binary and is named once — `Binary file <path> matches` —
instead of being dumped. The optional prefix narrows the walk to the paths
that start with it (`mygit grep TODO src/`). The exit code is made for
scripts: 0 when anything matched, 1 when nothing did — so `mygit grep
needle >/dev/null || echo not found` just works. Searching committed
revisions or the staged snapshot is future work; `blame` and `show`
answer questions about history.

## How do I undo a commit? Does `revert` rewrite history?

It never rewrites anything. `mygit revert <hash|tag>` writes a *new*
commit whose content undoes the target: the three-way merge runs with
the target as base, HEAD as ours and the target's parent as theirs, so
exactly that commit's edits get unwound on top of whatever the tree
looks like now — including your later independent edits, which survive.
Add a commit, revert it and the file disappears; delete a file in one
commit, revert that and it comes back; if HEAD modified the same lines
afterwards, the same `<<<<<<<` markers and `Unmerged paths:` section a
conflicted merge shows appear, resolved with `add` and then `commit -m`
(the reversal commit has a single parent, so no merge state is kept).
Merge commits refuse without `-m 1`/`-m 2`, exactly like git: undoing a
merge is ambiguous without saying which parent line survives. The
dangerous alternative — rewriting the past — is deliberately absent:
history stays append-only, so a revert is always safe to share. The
engine mapping is in [ARCHITECTURE.md](ARCHITECTURE.md).

## When do I use `revert` and when `cherry-pick`?

They are the same engine pointed in opposite directions. `revert`
unwinds one commit's edits wherever they stand (base = the commit,
theirs = its parent); `cherry-pick` carries one commit's edits somewhere
new (base = its parent, theirs = the commit) — the classic move is
copying a bug fix from a feature branch onto `master` without merging
the whole branch, or back-porting a fix to an older branch. The same
honesty applies both ways: edits the commit did not make never move,
independent edits around them survive the textual merge, touching edits
conflict with the same markers, and the resulting commit is an ordinary
append-only single-parent commit — a clean pick under the original
message with a `(cherry picked from <hash>)` trailer, a conflicted pick
resolved with `add` + `commit -m` or backed out with `cherry-pick
--abort`. Picking a commit already carried by HEAD reports
`Nothing to pick` instead of duplicating it.

## Why does `branch -d` refuse on some branches?

`-d` only deletes work that is reachable from your current HEAD, so a
mistake cannot throw away commits. A branch whose tip is not an ancestor
of HEAD needs `-D`, which says you understand the commits become
unreachable. Since 1.5, reachability walks both parents of every merge
commit — a branch you merged in is deletable with plain `-d`.

## Why does `checkout` refuse when the tree is dirty, but `checkout -b` does not?

`checkout` rewrites files; refusing is cheaper than stashing and the
error tells you what to do (`commit or 'mygit restore' them first`).
`checkout -b` writes no files at all — it creates a ref at HEAD and
re-points the symbolic HEAD — so there is nothing to lose, and unstaged
edits ride along to the new branch, the same trade git makes. The same
philosophy extends to merges: any merge refuses over a dirty tree, and
`checkout` refuses entirely while a merge is in progress, so the merge
state can never dangle across branches.

## How do I use the Android build?

Grab `mygit-vX.Y.Z-android-arm64.tar.gz` from a release page, unpack it,
and push the binary to a device or Termux installation:

```bash
tar xzf mygit-vX.Y.Z-android-arm64.tar.gz
adb push mygit /data/local/tmp/ && adb shell chmod +x /data/local/tmp/mygit
# or in Termux over adb: cp into ~/bin
```

The release binary links against bionic (`libc.so`, `libm.so`,
`libdl.so`) only — the C++ runtime is folded in with
`-static-libstdc++` — so it runs on stock Android 8.0+ with nothing
installed. You can verify: `readelf -d mygit` must list no
`libc++_shared.so`.

## What is the difference between `restore`, `checkout` and `rm`?

- `restore <file>` — discard **unstaged** edits to one file, back to the
  HEAD content. The index is untouched.
- `restore --staged <file>` — **unstage**: the index entry goes back to
  the HEAD version, and a file that was newly staged becomes untracked
  again. The working tree never moves, so no edit is ever lost. Refuses
  on an unresolved merge conflict — resolve it with `add` or back the
  merge out with `merge --abort` first.
- `checkout <target>` — move the whole working tree (and HEAD) to a
  branch, tag or commit. Refuses when unstaged changes would be lost.
- `rm [--cached] <file>` — remove a tracked file. Bare `rm` deletes it
  from disk **and** stages the deletion (commit it to record the
  removal); `rm --cached` only forgets the index entry, the file stays
  on disk as untracked.

## Does it track subdirectories?

Yes — and since 1.9 `mygit add` understands them too: `mygit add src`
stages every file under `src/`, `mygit add .` stages the whole tree, and
`-A`/`--all` mean the same as `.`. Index keys keep the relative path with
`/` separators (`src/util/util.cpp`) and checkout, clone and stash
restore files under their directories on every platform. Directory adds
skip `.mygitignore` matches quietly — like git's bulk adds — and refuse
with an error when a directory holds nothing stageable (empty, or
everything ignored). Empty directories themselves are invisible (there
is no directory model, only files), `.mygitignore` patterns work on both
components and rooted paths (see [CONFIGURATION.md](CONFIGURATION.md)),
and the object store is never walked into — not even a nested
repository's own `.mygit/`.

## Are filenames with spaces supported?

Yes, since 1.17. The index used to split every line on whitespace, so a
path containing a space was silently mis-parsed — the honest answer then
was "not safely, and fixing it means a format change". The fix landed as
index format 2: entries list the 64-hex object hash first and the path
last, so the separator position is fixed and the path may hold anything
but a line break. The same layout applies to the file lists inside commit
records. Repositories last touched by an older binary keep reading — the
marker line decides which rule parses the file, and the first staging
write upgrades the index in place. Every command takes such paths: add,
status, diff, the three-way merge and its conflict flow, stash, grep,
blame, revert, cherry-pick, clone, and push/fetch/pull across
repositories. Line breaks in a path are still refused, because every
on-disk format is line-based.

## Is it fast?

Fast enough for its size class. `log` is within ~30% of git; the
content-rehashing design (`add`, `status`, `checkout`) is 3–5x slower
than git's stat-cached index by design. The exact numbers, workload and
methodology are in [BENCHMARKS.md](BENCHMARKS.md), and the harness is
reproducible on your machine.

## Where is the configuration file?

There isn't one, on purpose. The entire configuration surface is two
things — the `MYGIT_COLOR` environment variable and the `.mygitignore`
file — both documented in [CONFIGURATION.md](CONFIGURATION.md).
Repository paths are compile-time constants in `MyGit.hpp` for anyone
who genuinely wants to rename `.mygit/`.

## How do I report a bug?

Open an issue with the bug template (`.github/ISSUE_TEMPLATE/`): command
run, expected vs actual, output with `MYGIT_COLOR=never`, and platform.
Even better: add a failing case to `scripts/test.sh` and link the PR —
that is usually a one-line reproduction given the suite's conventions.
