# Contributing to MyGit

Thanks for considering a contribution! This project follows a few simple
rules that keep it healthy. Please read this before opening a pull request.

## How to contribute

1. **Open an issue first** for anything bigger than a typo — describe the
   problem or the feature so we can agree on the approach before code is written.
2. **Fork the repo** and create a topic branch from `main`:
   `git checkout -b feat/my-change`
3. **Make your change** with focused commits (one logical change per commit).
4. **Add or update tests** for anything you change. A fix without a test
   that reproduces the bug will likely be asked for one.
5. **Run the checks below locally** and make sure they pass.
6. **Open a pull request** with a short description: what changed, why,
   and how you tested it.

## Project setup & checks

The build is a plain make invocation, or one g++ line if you prefer:

```bash
make            # incremental build into build/
make test       # build + the end-to-end suite in scripts/test.sh
make clean

# equivalent one-liner
g++ -std=c++17 -Wall -Wextra -Wpedantic src/*.cpp -I include -o mygit && bash scripts/test.sh ./mygit
```

`scripts/test.sh` is the contract: 108 end-to-end checks that run in a
throwaway directory, no framework involved. New commands or changed
behavior need checks there — CI runs the same script with gcc, clang,
MinGW and an MSVC compile check, so what passes locally is what gates
the merge.

If your change touches the hot paths (`add`, `status`, `checkout`), a
before/after run of `python3 scripts/benchmark.py ./mygit` is welcome in
the PR description; the harness and methodology live in
[docs/BENCHMARKS.md](docs/BENCHMARKS.md).

## Ground rules

- Keep the public behavior stable unless the issue explicitly calls for a change.
- Match the existing code style; don't mix reformatting with functional changes.
- Write commit messages in the imperative mood, e.g. `fix: handle empty payload`.
- New dependencies need a justification in the PR description — the
  zero-dependency promise is a feature, not an accident.
- Release artifacts are built by CI from a `v*` tag; don't commit binaries.

## Reporting bugs

Use the bug report issue template and include reproduction steps, the
expected behavior, and your environment. The more reproducible the report,
the faster the fix.
