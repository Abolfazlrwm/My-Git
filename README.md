# MyGit

[![CI](https://img.shields.io/github/actions/workflow/status/Abolfazlrwm/My-Git/ci.yml?branch=main&label=CI&labelColor=1a1b26)](https://github.com/Abolfazlrwm/My-Git/actions) [![Release](https://img.shields.io/github/v/release/Abolfazlrwm/My-Git?label=release&labelColor=1a1b26)](https://github.com/Abolfazlrwm/My-Git/releases) [![C++17](https://img.shields.io/badge/C%2B%2B-17-00599C?style=flat&logo=cplusplus&labelColor=1a1b26)](https://en.cppreference.com) [![License: MIT](https://img.shields.io/badge/License-MIT-3fb950?style=flat&labelColor=1a1b26)](LICENSE)

MyGit is a small version control system I wrote to understand how tools like
git actually work under the hood. It runs in the terminal, stores everything
as content-addressed SHA-256 objects, and supports the daily loop end to end:
`init`, `add`, `commit`, `log`, `diff`, `status`, `branch`, `merge`, `tag`,
`checkout`, `show`, `restore`, `rm`.

It is not a git replacement and it is not trying to be one — no remotes, no
clone, no packfiles. It is a from-scratch implementation of the core ideas in
about 2,000 lines of C++17 with no external libraries, down to the SHA-256
implementation and the diff algorithm.

<p align="center"><img src="assets/terminal-demo.png" alt="a real mygit session" width="88%"></p>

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
[master 45e8098] first snapshot - 2 files, 25 bytes

# edit app.cpp, then look at what changed before staging it
$ mygit diff
diff -- app.cpp
@@ -1 +1 @@
-void run() {}
+void run() { return 0; }

$ mygit add app.cpp
Staged file: app.cpp
$ mygit commit -m "handle empty args"
[master 0e9eaeb] handle empty args - 2 files, 36 bytes

$ mygit log --oneline
* 0e9eaeb handle empty args
* 45e8098 first snapshot

# branch off, experiment, come back
$ mygit branch json-support
Created branch 'json-support'
$ mygit checkout json-support
Switched to branch 'json-support'
...work, commit, work, commit...
$ mygit checkout master
Switched to branch 'master'
$ mygit merge json-support
Fast-forward
  0e9eaeb -> 9045897 (json-support)

$ mygit tag v0.1
Created tag 'v0.1' at 9045897
$ mygit status
On branch master
nothing to commit, working tree clean
```

`mygit help` prints the full command list.

## Commands

| Command | What it does |
| --- | --- |
| `init` | create `.mygit/` in the current directory |
| `add <file>...` | stage one or more files (`.mygitignore` respected) |
| `commit -m <msg>` | snapshot the staging area |
| `log [--oneline]` | walk the commit chain, newest first |
| `diff [--staged]` | git-style line diff with `@@` hunk headers: tree vs index, or index vs HEAD |
| `status` | staged, unstaged and untracked changes |
| `branch [name]` | list branches, or create one; `-d`/`-D` delete |
| `checkout <name>` | switch to a branch or tag, or detach at a commit |
| `checkout -b <name>` | create a branch at HEAD and switch to it in one step |
| `merge <branch>` | fast-forward the current branch (diverged histories are refused) |
| `tag [name [hash]]` | list tags, or tag a commit; `tag -d <name>` deletes one |
| `cat-file <hash>` | dump a raw object or commit record (plumbing) |
| `restore <file>` | discard unstaged edits, back to HEAD's content |
| `rm [--cached] <file>` | remove a file, staging the deletion |
| `show <hash|tag>` | inspect one commit, with file sizes |
| `version` | print the version |

Checkout refuses to run over unstaged changes, `rm` refuses when the file
differs from the index, and `merge` only moves a branch forward — the tool
would rather stop than quietly destroy work. Diffs render git-style: cyan
`@@` hunk headers, red removals, green additions. Colors appear when stdout
is a terminal and stay off in pipes; `MYGIT_COLOR=always|never` overrides.

## How it works

Everything lives inside `.mygit/`, all of it plain text:

```
.mygit/
├── objects/     # file contents, named by their SHA-256
├── commits/     # one text file per commit
├── refs/heads/  # one file per branch, holding its tip commit id
├── tags/        # one file per tag, holding the tagged commit id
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
- **Merge.** Fast-forward only: if the current branch is an ancestor of the
  target, its ref simply slides up to the target tip after the tree is
  rewritten. When the histories diverged, there is no merge commit to
  invent, so the command stops and says so.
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

- Merge is fast-forward only. Diverged branches refuse to merge rather than
  fake a three-way merge the object model can't represent yet.
- No remotes: no clone, push, pull. Everything is a single local repository.
- Commit ids fold in a microsecond timestamp: two commits that share
  parent, message and tree inside the same microsecond would collapse into
  one id — unreachable in practice, but the model allows it.
- There is no stash. `checkout` protects unstaged changes by refusing, but
  a stash command would be friendlier.
- Empty directories are never tracked; the index only knows files.
- The diff and index tables are in-memory; huge files will hurt.

Things I'd like to get to eventually live in the
[open issues](https://github.com/Abolfazlrwm/My-Git/issues) — a real
three-way merge being the big one.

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

`scripts/test.sh` runs 123 end-to-end checks in a throwaway directory — the
happy path (init, add, commit, diff, show, log, branch, merge, tag,
restore, checkout, cat-file) plus the error paths (double init, missing
files, unknown hashes, dirty checkouts, diverged merges, forced deletions),
exit-code assertions, so refusals are visible to scripts, not just
printed, and pinning tests for the diff hunk grouping, the real SGR color
codes, the ISO commit dates and the same-second commit collision. One
check computes the expected SHA-256 independently of the tool
(coreutils `sha256sum`, or `shasum`/`openssl` where that doesn't exist) and
verifies the object store actually named the object that way:

```bash
make test
# or
g++ -std=c++17 src/*.cpp -I include -o mygit && bash scripts/test.sh ./mygit
```

CI runs the same suite with gcc and clang on Linux, clang on macOS, and
MinGW g++ plus an MSVC compile check on Windows, on every push.

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md). Small fixes, docs and test additions
are the easiest place to start. If in doubt, open an issue first. Releases
are tagged `v*`; CI attaches binaries for Linux, Windows, macOS and Android
to the release automatically.

## License

[MIT](LICENSE)
