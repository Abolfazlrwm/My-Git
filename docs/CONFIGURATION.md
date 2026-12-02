# Configuration

MyGit is deliberately small to configure: two runtime settings, no config
file, plus git-style executable hooks. This page is the complete list.

## `MYGIT_COLOR` — terminal colors

By default output is colored only when stdout is an interactive terminal;
pipes and CI logs stay plain. Override the detection:

| Value | Behavior |
| --- | --- |
| *(unset)* | colors when stdout is a TTY |
| `always` | force ANSI colors on, even through a pipe |
| `never` | force colors off, even on a TTY |

```bash
MYGIT_COLOR=never mygit status        # plain output for scripts
mygit log | less -R                   # pipe? use always to keep colors:
MYGIT_COLOR=always mygit log | less -R
```

Colors used: green (additions, current branch), red (deletions, dirty
entries), yellow (hashes), bold (section headers). Every color helper is
re-checked at call time, so one `MYGIT_COLOR` value governs the whole
run. The test suite exports `MYGIT_COLOR=never` so assertions never see
escape codes.

## `.mygitignore` — excluding files

One pattern per line, applied to relative paths from the repository
root. `mygit add` refuses to stage a matching file, and `status` keeps
it out of the untracked list. (Already-tracked files are unaffected —
the file only matters when it would be staged or listed as untracked.)

Explicit and bulk adds report ignored files differently, like git:
naming an ignored file directly prints `Skipping '<file>': matched by
.mygitignore` and succeeds, while a directory add (`add .`, `add src`)
skips matches silently and fails with `holds nothing to stage` when the
directory turns out to be empty or fully ignored.

| Pattern | Meaning |
| --- | --- |
| `*.log` | matches a path *component* anywhere — `build/x.log`, `x.log` |
| `tmp/` | trailing slash: a directory — everything under any `tmp/` |
| `docs/*.md` | contains a slash: anchored to the repository root |
| `build` | component match: the directory *and* its contents in status |
| `# comment` | lines starting with `#` are comments; blank lines ignored |

Wildcards: `*` matches any run of characters within one path component,
`?` matches exactly one character (never `/`). There is no `!` negation
and no nested `.mygitignore` files — only the root file is read.

Example:

```gitignore
# build output
*.o
build/
# editor noise
*.swp
.idea/
# anchored: only the top-level notes are ignored
/todo.md
```

## Hooks — scripts around a commit

`mygit init` creates `.mygit/hooks/`. Drop an executable script in there
and every explicit commit passes through it; there is no config to flip.

| Hook | When it runs | Exit code meaning |
| --- | --- | --- |
| `pre-commit` | after the staging checks, before the commit is written | nonzero vetoes the commit |
| `post-commit` | after a successful commit | ignored — the commit is already done |

The rules, matching git's behavior:

- a missing hook changes nothing; hooks are opt-in
- the hook runs in the repository root, and its stdout/stderr reach the
  terminal as-is — a vetoing pre-commit prints its own complaint
- on POSIX the hook must be executable (`chmod +x`); an existing but
  non-executable `pre-commit` refuses the commit with
  `error: cannot run ...`, exactly like git
- on Windows hooks run through `sh`, exactly like Git for Windows — the
  same POSIX scripts work there; without an `sh` on PATH the hook is
  refused with `error: cannot run ...` instead of failing silently
- only explicit commits pass the gate: the auto-commit a clean
  `mygit merge` creates runs no hooks (git does the same), and stash
  entries are not commits through the gate either
- a vetoed commit writes nothing — no commit object, no HEAD move — and
  a veto during a merge-concluding commit leaves the merge in progress,
  so fixing the hook and re-running `mygit commit` concludes it

A lint gate in four lines:

```sh
#!/bin/sh
# .mygit/hooks/pre-commit — block commits while TODO markers remain
if grep -rn 'TODO' . --exclude-dir=.mygit 2>/dev/null | head -1 | grep -q .; then
  echo "pre-commit: TODO markers found; clean them first" >&2
  exit 1
fi
```

## Shell completion

`completion/mygit.bash` adds tab completion for commands, flags, and
branch/tag names read straight from `.mygit/`:

```bash
source completion/mygit.bash                       # current shell
mkdir -p ~/.local/share/bash-completion/completions
cp completion/mygit.bash ~/.local/share/bash-completion/completions/mygit
```

## Compile-time paths

The repository layout lives as constants at the top of the private
section of `include/MyGit.hpp`:

```cpp
const std::string root_dir    = ".mygit";
const std::string objects_dir = ".mygit/objects";
const std::string refs_dir    = ".mygit/refs/heads";
...
```

Renaming the store root is a one-file change, followed by a full test
run — the suite pins the layout (`.mygit/HEAD`, `refs/heads`,
checksum-named objects), so any inconsistency fails immediately.

## What is deliberately *not* configurable

No user.name/user.email: commit records carry no author identity (see
[INTERNALS.md](INTERNALS.md) for the record format). No editor
integration (mygit never launches an editor), no aliases, no
per-repository settings file — every addition here is
scrutinized against the project's size budget. If you miss something,
an issue explaining the use case is the right channel.
