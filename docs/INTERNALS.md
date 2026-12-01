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
├── tags/        # one file per tag, containing the tagged commit id
├── index        # staging area: path -> object hash, one entry per line
└── HEAD         # "ref: refs/heads/<branch>", or a commit id when detached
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

`.mygit/index` is a flat map, one `path hash` pair per line:

```
README.md 165245421fa8be6cc67ead6130a3dc539390ebc77945071b1d7dd696c2d9a7bb
```

`add` upserts a line, `rm` and `rm --cached` remove it. There is no
directory model: entries are just strings, so `src/main.cpp` works but
empty directories are invisible to the tool.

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

`merge <branch>` is fast-forward only. The check is a parent-chain walk:
if the current tip appears anywhere in the target's ancestry, the current
branch simply moves to the target tip — same tree rewrite checkout does,
then the ref moves. If the target is an ancestor of the current tip, the
command reports "Already up to date". Anything else (both sides moved) is
refused: the object model has no room for a merge commit with two parents
yet, and inventing one silently would be worse than refusing.

## Commits

A commit is a text file in `.mygit/commits/`, named by its id:

```
<parent id, empty for the first commit>
<ISO-8601 timestamp, microsecond precision>
<message>
--FILES--
<path> <object hash>   (repeated per file)
```

The commit id is `sha256(parent id + message + timestamp + every
path/hash pair)`. Consequences worth knowing:

- committing the exact same snapshot twice collapses onto the same id
  instead of forking the history
- ids include a microsecond timestamp, so a collision needs identical
  parent, message and tree inside one microsecond — the window reported
  in issue #6 was a whole second wide and is now effectively closed
- parents form a singly-linked chain, so history is a walk, not a graph;
  a three-way merge would need a second parent field first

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
Unstaged mode compares the index with the working tree, `--staged`
compares HEAD with the index. Edits are grouped git-style: each hunk
carries a `@@ -a,b +c,d @@` header, keeps three unchanged lines of
context, and hunks merge when their context would touch. Files whose
line counts multiply past the table budget get a notice instead of a
stall. Colors (red removals, green additions, cyan headers) appear only
when stdout is a terminal.

## History of the hash

- v1.0 used `std::hash` — implementation defined, which broke the whole
  idea of a portable content store
- v1.1 used 64-bit FNV-1a — stable across machines, but only accident-proof
- v1.2 uses SHA-256, implemented by hand in `src/SHA256.cpp` so the
  project keeps its zero-dependency promise

## Sharp edges

- merge is fast-forward only; diverged branches stop with an error
- there is no author field; commits are anonymous
- the whole index and diff tables live in memory during a command
