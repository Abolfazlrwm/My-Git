# MyGit

[![CI](https://img.shields.io/github/actions/workflow/status/Abolfazlrwm/My-Git/ci.yml?branch=main&label=CI&labelColor=1a1b26)](https://github.com/Abolfazlrwm/My-Git/actions) [![C++17](https://img.shields.io/badge/C%2B%2B-17-00599C?style=flat&logo=cplusplus&labelColor=1a1b26)](https://en.cppreference.com) [![License: MIT](https://img.shields.io/badge/License-MIT-3fb950?style=flat&labelColor=1a1b26)](LICENSE)

MyGit is a small version control system I wrote to understand how tools like
git actually work under the hood. It runs in the terminal, stores everything
as content-addressed objects, and has just enough commands to track the
history of a project: `init`, `add`, `commit`, `log`, `checkout`, `status`.

It is not a git replacement and it is not trying to be one — no branches, no
remotes, no merge. It is a from-scratch implementation of the core ideas in
about 500 lines of C++17 with no external libraries.

<p align="center"><img src="assets/terminal-demo.png" alt="a real mygit session" width="88%"></p>

## Build

No CMake, no dependencies, one command:

```bash
g++ -std=c++17 -Wall -Wextra -Wpedantic src/*.cpp -I include -o mygit
```

Any compiler with C++17 support works — `<filesystem>` is the only "modern"
requirement. I develop and test on Linux with GCC; there is a small `#ifdef`
for Windows (`_mkdir`), but I honestly don't test that path often.

## Usage

```bash
$ mygit init
Initialized empty MyGit repository in .mygit/

$ mygit add README.md app.cpp          # one or more files
$ mygit commit -m "first snapshot"
[master 3daad68] first snapshot - 2 files, 70 bytes

$ mygit log --oneline
* 335e879 handle empty args
* 3daad68 first snapshot

$ mygit checkout 3daad68               # short or full hash
HEAD is now at 3daad68 (2 files restored)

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
| `checkout <hash>` | restore the tree of a past commit (short hashes OK) |
| `status` | staged changes vs. last commit, plus unstaged edits |
| `help` | print the command list |

## How it works

Everything lives inside `.mygit/`, all of it plain text:

```
.mygit/
├── objects/   # file contents, named by their content hash
├── commits/   # one text file per commit
├── index      # staging area: path -> object hash
└── HEAD       # id of the current commit
```

- **Object store.** `add` writes a file's bytes to `objects/` under a 64-bit
  FNV-1a hash of its content. Two files with identical content share one
  object, and re-adding an unchanged file lands on the same name again.
- **Commits.** A commit is a small text file: parent id, timestamp, message,
  and the list of files it snapshots. The commit id is a hash of the parent,
  message, timestamp and contents, so committing the exact same snapshot
  twice collapses onto the same id instead of duplicating history.
- **Checkout.** Rewrites working files from the stored objects and moves
  HEAD. Files that appeared after the target commit are removed, so the
  tree stays faithful to what was actually committed.

After a few commits, open `.mygit/` in an editor — everything is readable,
which is half the point of this project.

## Known limitations

Saying this up front, since it is a learning project:

- One implicit branch (`master`). No branches, no merge, no remotes.
- No `diff` and no `rm`; you can stage and commit, but not inspect or
  unstage changes yet.
- FNV-1a is fast but **not cryptographic** — it prevents accidents, not
  tampering. Swapping in SHA-256 would be a genuinely useful contribution.
- Commit ids include a `ctime()` timestamp: two commits in the same second
  with identical content and message would collapse into one id.
- There is no stash. `checkout` overwrites tracked files, so uncommitted
  edits to them are gone.
- Empty directories are never tracked; the index only knows files.

## Tests

`scripts/test.sh` runs an end-to-end pass in a throwaway directory — init,
multi-file add, commit, log, checkout, plus the error paths (double init,
missing file, unknown hash, committing with nothing staged):

```bash
g++ -std=c++17 src/*.cpp -I include -o mygit && bash scripts/test.sh ./mygit
```

CI runs the same script on every push.

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md). Small fixes, docs and test additions
are the easiest place to start. If in doubt, open an issue first.

## License

[MIT](LICENSE)
