# Changelog

All notable changes to MyGit are documented here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and the project
uses [Semantic Versioning](https://semver.org).

## [1.2.0] - 2026-11-25

### Added

- `diff` command: line diff with context between the working tree and the
  index (`mygit diff`), or between HEAD and the index (`mygit diff --staged`)
- `show <hash>`: inspect a single commit with its file sizes; resolves
  short hashes and `HEAD`
- `rm --cached <file>...`: unstage files without touching the working tree
- `version` / `--version`
- SHA-256 object naming, implemented from scratch in `SHA256.{hpp,cpp}`
  (FIPS 180-4, zero dependencies) — see `docs/INTERNALS.md`
- `Makefile` with incremental builds and a `make test` target
- `scripts/test.sh` grew from 16 to 36 checks, including one against
  coreutils `sha256sum` so object naming cannot silently regress
- CI builds with gcc and clang; tag pushes attach a linux tarball and its
  checksum to the release

### Changed

- Object and commit file names are now 64-character SHA-256 hex strings.
  Repositories created with 1.1 keep their history files but the store
  needs a fresh `init`.

## [1.1.0] - 2026-11-23

### Fixed

- `init` silently created no repository on Linux: it shelled out with the
  Windows-only redirect `mkdir ... > nul 2>&1`, which failed, left a stray
  file named `nul`, and still printed success
- object names came from `std::hash`, which is implementation-defined;
  replaced with 64-bit FNV-1a so names are stable across machines
- committing twice in a row duplicated the last snapshot under a new
  timestamp; the staging area now resets to HEAD after a commit
- the CI "smoke test" ran `./mygit help`, a command that did not exist

### Added

- multi-file `add`, `log --oneline`, short-hash `checkout`, honest `status`
- commit output with file count and byte size
- an end-to-end test suite wired into CI

## [1.0.0] - 2026-02-13

### Added

- first cut: init, add, commit, log, checkout, status over a
  content-addressed object store
