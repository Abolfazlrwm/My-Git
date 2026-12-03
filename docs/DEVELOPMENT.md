# Development

Everything you need to hack on MyGit locally: build systems, test suite,
how to add a command, benchmarks and the release process. For how the code
is structured, read [ARCHITECTURE.md](ARCHITECTURE.md) first; for the bytes
on disk, [INTERNALS.md](INTERNALS.md). Contribution etiquette lives in
[CONTRIBUTING.md](../CONTRIBUTING.md).

## Environment

The only hard requirement is a C++17 compiler and `make`. There are no
external libraries — `<filesystem>` is the newest thing in the tree.

| Platform | Toolchain | Notes |
| --- | --- | --- |
| Linux | g++ or clang++ | the primary development environment |
| macOS | Apple clang | plain `make` |
| Windows | MinGW g++ | runs the full test suite in CI |
| Windows | MSVC (cl.exe) | compile check + `version` smoke run |
| Android | NDK clang++ | cross-compiled arm64, links bionic only |

Convenience flags the Makefile understands:

```bash
make CXX=clang++          # pick a compiler
make CXXFLAGS="-O2 ..."   # override the default -Wall -Wextra -Wpedantic
make LDFLAGS=...          # extra link flags (the Android build uses
                          # -static-libstdc++ this way)
```

The code is Windows-aware where it must be: directory creation goes
through `MYGIT_MKDIR` (`mkdir` vs `_mkdir`), TTY detection through
`_isatty`/`isatty`. Paths inside `.mygit/` and in the index always use
forward slashes.

## Project layout

```
include/         MyGit.hpp, Merge.hpp, SHA256.hpp, Diff.hpp, Term.hpp, version.hpp
src/             main.cpp (dispatch), MyGit.cpp (core), Refs.cpp (refs),
                 Merge.cpp (three-way merge), SHA256.cpp, Diff.cpp
scripts/test.sh  the end-to-end suite — the merge gate
scripts/benchmark.py  reproducible benchmark harness (docs/BENCHMARKS.md)
completion/mygit.bash  bash completion
docs/            INTERNALS, ARCHITECTURE, DEVELOPMENT (this file), FAQ,
                 CONFIGURATION, BENCHMARKS
.github/         CI + release workflows, issue/PR templates
```

## The test suite

`scripts/test.sh` is the contract. It takes the binary as its first
argument, runs everything inside a `mktemp -d` throwaway directory, and
leaves nothing behind:

```bash
make test                      # what CI runs
bash scripts/test.sh ./mygit   # equivalent, direct
```

Conventions the suite uses (keep them in new tests):

- `check <desc> <expected-substring> <output>` — grep-style assertions on
  command output, run with `2>&1` so stderr messages count.
- `check_file` / `check_missing` / `check_dir` — state assertions on disk.
- `expect_ok` / `expect_fail <desc> <$?>` — **exit-code assertions.** Any
  command that refuses work must be pinned here; a new command without a
  failing-path test is not done.
- Hash values are cross-checked against the system `sha256sum` (or
  `shasum`/`openssl`), never trusted from the binary under test.

The suite is plain bash on purpose: no framework, no runner, portable
enough to run unchanged under MinGW's git-bash. Two exec-bit refusal
checks are POSIX-only (a `uname` guard skips them on Windows, where sh
runs scripts regardless of the emulated bit). Merge behavior has its
own battery: clean auto-resolves, conflict markers, resolution via `add`
and `rm`, `--abort`, modify/delete and add/add conflicts, unrelated
histories (against a hand-built second root), and merge-base lookups
through earlier merge commits. A pure C++ text merge means most merge
rules are pinned without a repository in sight. Hooks have one too:
veto, pass-through, output visibility, the non-executable refusal,
post-commit fire-and-forget, the merge auto-commit staying hook-free,
and a veto during a merge-concluding commit leaving the merge state
intact for a retry. Staging has its own battery as well: directory adds
(nested keys, dotfiles, `.`/`-A`/`--all`, quiet ignore handling, the
nested-repo store that must never leak in), materialization of nested
paths across checkout and clone, and every `restore --staged` path —
new file, modified file, unknown file, and the refusal while a merge
conflict is unresolved.

### Sanitizers

CI has a job that rebuilds with AddressSanitizer + UndefinedBehaviorSanitizer
and runs the full suite again — the same 457 checks, watching for memory
errors and UB instead of output strings. To reproduce it locally:

```bash
make clean && make CXX=g++ \
  CXXFLAGS="-std=c++17 -Wall -Wextra -Wpedantic -g -O1 \
            -fsanitize=address,undefined -fno-omit-frame-pointer" mygit
bash scripts/test.sh ./mygit
```

Any sanitizer report fails the run with a stack trace. The tree is
expected to stay clean here; a check that only passes without sanitizers
is a bug. clang++ accepts the same flags if you want leak detail ASan
does not print under g++.

## Adding a command: the full walkthrough

The six places a new command touches, using `cat-file` as the reference:

1. **Interface** — declare it in `include/MyGit.hpp`:
   ```cpp
   bool cat_file(const std::string &hash);
   ```
   Return `bool` so `main.cpp` can translate it into an exit code.
2. **Implementation** — in `src/MyGit.cpp` (or `src/Refs.cpp` for
   branch/tag logic). Start every implementation with the repo check and
   end every refusal path with `return false`:
   ```cpp
   if (!repo_exists()) { cerr << "fatal: ..."; return false; }
   ```
3. **Dispatch** — one `else if` in `src/main.cpp`, assigning to `ok`:
   ```cpp
   else if (cmd == "cat-file" && argc > 2)
       ok = git.cat_file(argv[2]);
   ```
4. **Help** — one line in `print_help()`, aligned with the others.
5. **Completion** — add the command (and its flags) to
   `completion/mygit.bash`.
6. **Tests** — passing and failing cases in `scripts/test.sh`, plus the
   README command table row and a CHANGELOG entry.

If the command touches `add`, `status` or `checkout`, run the benchmark
before and after (below) and mention the delta in the PR.

## Benchmarks

```bash
python3 scripts/benchmark.py ./mygit
```

Nine scenarios over a deterministic 300-file tree, medians of repeated
runs, with git on the same machine as a reference point. Methodology and
current numbers live in [BENCHMARKS.md](BENCHMARKS.md). The known hot spot
is `add`: MyGit re-hashes every file on every call (no stat cache), a
deliberate simplicity trade — do not "fix" it casually, it changes the
integrity guarantees.

## Release process

1. **Green first.** `make test` locally; CI runs the same suite on four
   platforms (gcc/clang Linux, macOS clang, MinGW Windows, MSVC compile
   check).
2. **Bump the version** in `include/version.hpp` and add the release
   section to `CHANGELOG.md` (Keep a Changelog format, SemVer discipline:
   behavior and CLI additions are MINOR, fixes are PATCH).
3. **Tag and push the tag** — the annotated tag triggers the release
   workflow:
   ```bash
   git tag -a vX.Y.Z -m "vX.Y.Z"
   git push origin main vX.Y.Z
   ```
4. **Let CI build the assets.** The release workflow compiles one binary
   per platform and attaches
   `mygit-vX.Y.Z-{linux-x86_64,macos-arm64,windows-x86_64}.tar.gz|zip`
   plus `.sha256` checksum files (bare filenames, so `sha256sum -c` works
   straight in the download directory). The Android job cross-compiles
   arm64 with the NDK against bionic, so no `libc++_shared.so` is needed
   on device.
5. **Verify the release page**: eight assets, checksums validate, and on
   a Linux shell `sha256sum -c mygit-...tar.gz.sha256` reports OK.

The version constant lives in exactly one place
(`include/version.hpp`); `version` and the help banner read it from
there, so a release edit is a one-line change plus the changelog.
