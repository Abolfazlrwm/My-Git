# Internals

Everything MyGit does happens inside a single `.mygit/` directory, and
every artifact in it is plain text. This document describes the formats
so the next person (usually future me) can poke around without reading
all of the code first.

## Layout

```
.mygit/
├── objects/   # one file per unique file content, named by its hash
├── commits/   # one file per commit, named by the commit id
├── index      # staging area: path -> object hash, one entry per line
└── HEAD       # id of the commit currently checked out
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

`add` upserts a line, `rm --cached` removes it. There is no directory
model: entries are just strings, so `src/main.cpp` works but empty
directories are invisible to the tool.

## Commits

A commit is a text file in `.mygit/commits/`, named by its id:

```
<parent id, empty for the first commit>
<ctime timestamp>
<message>
--FILES--
<path> <object hash>   (repeated per file)
```

The commit id is `sha256(parent id + message + timestamp + every
path/hash pair)`. Consequences worth knowing:

- committing the exact same snapshot twice collapses onto the same id
  instead of forking the history
- ids include a `ctime()` string, so two commits in the same second with
  identical trees and messages collide. Nothing guards against that yet;
  a per-repository counter would fix it
- parents form a singly-linked chain. There are no branches, so checkout
  simply moves HEAD along the chain

## Checkout

`checkout` resolves the argument (full id, unique short prefix, or
HEAD), rewrites every file listed in the commit from the object store,
deletes tracked files that appeared after the target commit, and moves
HEAD. Uncommitted edits to tracked files are overwritten — there is no
stash.

## Diff

`diff` compares snapshots line-by-line over a longest-common-subsequence
table: context lines get a space prefix, removals `-`, additions `+`.
Unstaged mode compares the index with the working tree, `--staged`
compares HEAD with the index. Whole files are diffed — no hunk
collapsing, no color — and files whose line counts multiply past the
table budget get a notice instead of a stall.

## History of the hash

- v1.0 used `std::hash` — implementation defined, which broke the whole
  idea of a portable content store
- v1.1 used 64-bit FNV-1a — stable across machines, but only accident-proof
- v1.2 uses SHA-256, implemented by hand in `src/SHA256.cpp` so the
  project keeps its zero-dependency promise

## Sharp edges

- one implicit branch named `master`
- commit ids depend on locale-dependent `ctime()` output
- there is no author field; commits are anonymous
- the whole index and diff tables live in memory during a command
