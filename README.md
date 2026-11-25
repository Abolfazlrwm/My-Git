# MyGit

[![CI](https://img.shields.io/github/actions/workflow/status/Abolfazlrwm/My-Git/ci.yml?branch=main&label=CI&labelColor=1a1b26)](https://github.com/Abolfazlrwm/My-Git/actions) [![Release](https://img.shields.io/github/v/release/Abolfazlrwm/My-Git?label=release&labelColor=1a1b26)](https://github.com/Abolfazlrwm/My-Git/releases) [![C++17](https://img.shields.io/badge/C%2B%2B-17-00599C?style=flat&logo=cplusplus&labelColor=1a1b26)](https://en.cppreference.com) [![License: MIT](https://img.shields.io/badge/License-MIT-3fb950?style=flat&labelColor=1a1b26)](LICENSE)

MyGit is a small version control system I wrote to understand how tools like
git actually work under the hood. It runs in the terminal, stores everything
as content-addressed SHA-256 objects, and has just enough commands to track
the history of a project: `init`, `add`, `commit`, `log`, `diff`, `show`,
`checkout`, `status`.

It is not a git replacement and it is not trying to be one — no branches, no
remotes, no merge. It is a from-scratch implementation of the core ideas in
about 900 lines of C++17 with no external libraries, down to the SHA-256
implementation.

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
requirement. I develop and test on Linux with GCC and clang; there is a
small `#ifdef` for Windows (`_mkdir`), but I honestly don't test that path
often.

## Usage

```bash
$ mygit init
Initialized empty MyGit repository in .mygit/

$ mygit add README.md app.cpp          # one or more files
$ mygit commit -m "first snapshot"
[master c85abbe] first snapshot - 2 files, 71 bytes

# edit app.cpp, then look at what changed before staging it
$ mygit diff
diff -- app.cpp
-void run() {}
+void run() { return 0; }

$ mygit commit -m "handle empty args"
[master 12d9757] handle empty args - 2 files, 81 bytes

$ mygit log --oneline
* 12d9757 handle empty args
* c85abbe first snapshot

$ mygit show HEAD
commit 12d9757631ed7ec52a3edc6d8aaf7fc213502ddd114b344d214cbd034a816b57
parent c85abbee7bf77fb160db92b4f8c1ebf5e9c1ddfc95bd94f533bede1c698645be
Date:    Wed Nov 25 07:09:31 2026
Message: handle empty args
Files:
  README.md                   56 bytes
  app.cpp                     25 bytes

$ mygit checkout c85abbe               # short or full hash, or HEAD
HEAD is now at c85abbe (2 files restored)

$ mygit status
On branch master
nothing to commit (stage files with 'mygit add')
```

`mygit help` prints the full command list.

## Commands

| Command | What it does |
| --- | --- |
| `init` | create `.mygit/` in the current directory |
| `add <file>...` | stage one or more files |
| `commit -m <msg>` | snapshot the staging area |
| `log [--oneline]` | walk the commit chain, newest first |
| `diff [--staged]` | line diff: tree vs index, or index vs HEAD |
| `show <hash>` | inspect one commit, with file sizes |
| `checkout <hash>` | restore the tree of a past commit (short hashes and `HEAD` OK) |
| `status` | staged changes vs. last commit, plus unstaged edits |
| `rm --cached <file>...` | unstage files, keep them on disk |
| `version` | print the version |

## How it works

Everything lives inside `.mygit/`, all of it plain text:

```
.mygit/
├── objects/   # file contents, named by their SHA-256
├── commits/   # one text file per commit
├── index      # staging area: path -> object hash
└── HEAD       # id of the current commit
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
- **Checkout.** Rewrites working files from the stored objects and moves
  HEAD. Files that appeared after the target commit are removed, so the
  tree stays faithful to what was actually committed.

After a few commits, open `.mygit/` in an editor — everything is readable.
The full formats are documented in [docs/INTERNALS.md](docs/INTERNALS.md),
including the history of the hash function across releases.

## Known limitations

Saying this up front, since it is a learning project:

- One implicit branch (`master`). No branches, no merge, no remotes.
- `diff` shows whole files, no hunk collapsing (`@@` headers), no color.
- Commit ids include a `ctime()` timestamp: two commits in the same second
  with identical content and message would collapse into one id.
- There is no stash. `checkout` overwrites tracked files, so uncommitted
  edits to them are gone.
- Empty directories are never tracked; the index only knows files.
- The diff and index tables are in-memory; huge files will hurt.

Things I'd like to get to eventually live in the
[open issues](https://github.com/Abolfazlrwm/My-Git/issues) — branch
support being the big one.

## Shell completion

`completion/mygit.bash` adds tab completion for commands and flags:

```bash
source completion/mygit.bash   # or drop it into
                               # ~/.local/share/bash-completion/completions/mygit
```

## Tests

`scripts/test.sh` runs 36 end-to-end checks in a throwaway directory — the
happy path (init, add, commit, diff, show, log, checkout) plus the error
paths (double init, missing files, unknown hashes, committing with nothing
staged, plain `rm`). One check computes the expected SHA-256 with
coreutils `sha256sum` and verifies the object store actually named the
object that way:

```bash
make test
# or
g++ -std=c++17 src/*.cpp -I include -o mygit && bash scripts/test.sh ./mygit
```

CI runs the same suite with gcc and clang on every push.

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md). Small fixes, docs and test additions
are the easiest place to start. If in doubt, open an issue first. Releases
are tagged `v*`; CI attaches the linux binary to the release automatically.

## License

[MIT](LICENSE)
