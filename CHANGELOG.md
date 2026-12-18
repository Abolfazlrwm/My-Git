# Changelog

All notable changes to MyGit are documented here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and the project
uses [Semantic Versioning](https://semver.org).

## Unreleased

- `mygit verify-store` verifies stored blob and commit identities and their links without modifying a repository. SHA-256 can now verify a file using a fixed-size buffer.
- Push and fetch transfer parents before children and publish complete records before their refs. Incoming blob bytes are checked before publication. Failed transfers exit nonzero.
- Checkout, merge and push to a checked-out branch refuse obstructing files. Ordinary checkout and non-no-op merge also refuse a staged index; `checkout -b` continues to carry local changes.
- Staging the removal of the final tracked file now creates a valid empty snapshot. Single-file restore no longer replaces an edited file with empty bytes when its source object is missing.
- Clone copies store history by allowlist rather than copying and deleting local runtime settings. Malformed index rows now stop the operation instead of disappearing on the next write. Readers accept LF and CRLF metadata.
- Index, commit and ref updates in the core snapshot and local-transfer paths use checked same-filesystem replacement. This is per-file protection, not a multi-file transaction or a power-loss guarantee.

## [1.18.0] - 2026-12-05

### Added

- **`diff` speaks refs** — comparing two snapshots used to mean
  checking one out first (with the dirty-tree risk that implies). The
  command now takes up to two revision arguments, resolved through the
  same `resolve_target` set `merge` accepts: branches, tags,
  remote-tracking refs and commit ids, full or prefix.
  - `mygit diff <ref1> <ref2>` compares the two snapshots directly and
    prints one header line naming both sides and their short hashes
    before the per-file blocks.
  - `mygit diff <ref>` compares that snapshot to the working tree; the
    tracked set is the union of the ref's tree and the index, so a
    deletion on disk shows alongside content edits.
  - `mygit diff --staged <ref>` compares the snapshot to the index
    instead.
  - The refusals are explicit: a bad revision fails with
    `fatal: bad revision '...'` before any output, a third ref is
    refused, and `--staged` with two refs is refused (`--staged`
    already names its second snapshot).
- **`log` starts anywhere and caps** — the walk used to be pinned to
  HEAD, full length.
  - `mygit log <ref>` walks from a branch, tag, remote-tracking ref or
    commit id instead of HEAD; a merge commit's walk still covers both
    parent edges, and diamond histories still report each commit once.
  - `mygit log -n N` (alias `--max-count`) caps the printout to the
    newest N commits of the walked history, after the newest-first
    sort — flags and the starting ref combine freely:
    `mygit log --oneline -n 3 feature`.
  - The refusals are explicit: a bad revision, a `-n` without a
    number, a non-positive or non-numeric count, and a second starting
    ref all fail with messages that name the problem.
- **Shell completion follows the commands** — `log` and `diff` now
  complete flags first and branch/tag/tracking refs otherwise, and
  nothing completes after `-n` (the count is a number).

### Tests

- 39 new checks (649 → 688): every `diff` mode (two refs both ways,
  ref against the working tree, ref against the index, commit-prefix
  and tag sides, identical snapshots staying quiet, deletion on disk,
  bad revision, three refs, `--staged` with two refs) and every `log`
  surface (`-n` capping in both forms, branch and bare-commit starts,
  a tag as the walk start, bad revision, missing number, non-positive
  count, two starting refs).

## [1.17.0] - 2026-12-05

### Added

- **Paths with spaces, end to end** — the FAQ used to answer *"Are
  filenames with spaces supported?"* with *"Not safely"* and parked the
  fix on the roadmap, because the index split every line on whitespace:
  `mygit add "my notes.txt"` staged a broken entry without a word of
  complaint. This release deletes that answer. Every on-disk layout that
  pairs a path with a hash now holds paths with spaces, and the whole
  daily loop runs on them.
  - **Index format 2**: the file opens with a `mygit-index 2` marker and
    each entry lists the 64-hex object hash first, one space, then the
    path — the separator position is fixed, so the path may hold
    anything but a line break. Format 1 files (pre-1.17, path-first)
    read with the last-token-is-hash rule, which even recovers spaced
    paths an old binary had written into the file; any command that
    writes the index upgrades it in place, so the migration needs no
    user step and is pinned by tests both ways.
  - **Commit records list pairs hash-first too** (since 1.17). Records
    are immutable objects, so old ones keep their path-first layout and
    are read by shape forever; a file literally named like a 64-hex
    string fits both readings, and object existence breaks the tie. The
    commit id input is untouched, keeping every pre-1.17 history's ids
    computable by this build.
  - **The conflicts file lists `<kind> <path>` with the path last**, so
    a conflicted merge, revert or cherry-pick over `my notes.txt`
    resolves, reports `both modified: my notes.txt` and concludes the
    merge correctly.
  - Every command takes such paths now: `add` (named files and directory
    walks), `status`, `diff`, `restore`, `rm`, `checkout`, the three-way
    merge with its conflict flow, `stash`, `grep`, `blame`, `revert`,
    `cherry-pick`, `clone` (including a destination whose name holds a
    space) and `push`/`fetch`/`pull` across repositories, where the
    pushed-into checkout's index is rewritten in format 2 and reads
    clean.
- **`add` refuses paths with line breaks** with a named error. Every
  format here is line-based, so such a path could never round-trip;
  refusing at the door beats silently mis-parsing it later. The
  directory walk and a named file both check.

### Tests

- 47 new checks (602 → 649): add/commit/status/diff/restore over spaced
  names, diverged branches auto-merging on them, the full conflict flow
  (`CONFLICT (content)` naming the path, `both modified` in status, the
  conflicts file intact, resolution concluding the merge), stash park
  and pop, `grep` and `blame` over them, `revert` and `cherry-pick`,
  clone into a spaced destination, pull and push across repositories
  with the remote checkout staying clean, a file whose *name* is a
  valid 64-hex string surviving clone and checkout (the tie-break), the
  format 1 index migrating on first write with its spaced path
  recovered, a format 1 commit record reading and checking out, and
  both line-break refusals.

## [1.16.0] - 2026-12-05

### Added

- **`merge <ref>` speaks every ref** — the "Known limitations" list used
  to end the remotes entry with a to-do: *a fetched tip merges through
  `pull` — `merge` still speaks branch names only*. This release deletes
  the clause. Merge resolves its target through the same resolver every
  other revision-taking command uses, and the resolver itself learned a
  new layer: **branch → tag → remote-tracking ref → commit id/prefix**.
  - Remote-tracking refs join the universal resolver, so
    `mygit merge origin/master` merges a fetched tip without `pull`, and
    the free upgrades ride along for free: `checkout origin/master`
    (detached, announced as `remote-tracking ref: origin/master`),
    `show origin/master`, `blame <file> origin/master`, `revert` and
    `cherry-pick` of a tracking ref. The namespacing is safe by
    construction — branch, tag and remote names all pass
    `valid_ref_name`, which rejects `/` outright, so a tracking ref is
    always exactly one `<remote>/<branch>` pair and can never collide
    with the other two namespaces.
  - Merge outputs name the kind the way git phrases them: the
    auto-commit message is `Merge branch '<name>'` for a branch
    (unchanged), **`Merge remote-tracking branch 'origin/master'`** for
    a tracking ref — `pull` now says this too, through the same
    machinery — **`Merge tag '<name>'`** for a tag, and
    **`Merge commit '<id>'`** for a bare commit, where the label is the
    full resolved id rather than the prefix typed. Conflict markers,
    fast-forward, `--abort`, the dirty-tree guard and
    `Already up to date. ('<label>' is behind)` keep their shapes for
    every kind.
- Help, the checkout/merge refusal texts and bash completion say the
  accepted forms: merge completes `--abort`, branches, tags and
  `<remote>/<branch>` pairs read from `refs/remotes/`, checkout offers
  the tracking refs too.

### Tests

- 25 new checks (577 → 602): the behind-tag and HEAD no-ops with the
  kind in the message, a tag ahead fast-forwarding with its content
  landing, a diverged tag auto-merging into a `Merge tag` commit, a
  commit id prefix merging into a `Merge commit` with the full id and
  two parents, `merge origin/master` auto-merging and naming the remote,
  a touching tracking-ref merge conflicting with `>>>>>>> origin/master`
  markers and aborting clean, checkout detaching at a tracking ref,
  show and blame reading one, both refusal texts listing every accepted
  form, and help documenting `merge <ref>`.

## [1.15.0] - 2026-12-04

### Added

- **Local remotes** — the README's first "Known limitations" line said
  *"no network remotes: no push, pull or fetch"*; this release deletes
  it. Repositories now talk to each other over filesystem paths, in
  keeping with the zero-dependency philosophy: no network transport, no
  packing — objects travel as loose files exactly like `clone` moves
  them.
  - **`remote add <name> <path>`** registers a local repository (the
    path is validated to hold a real `.mygit/` store at add time, so a
    typo fails here rather than halfway through a push); `mygit remote`
    lists the names, `-v` adds their paths, `remote remove <name>`
    forgets one and deletes the tracking refs it owned. The table lives
    in `.mygit/remotes` as `name<TAB>path` lines, and `clone` leaves it
    behind like every other piece of per-checkout config.
  - **`push <remote> [branch|tag]`** walks the history the remote lacks
    and copies those commit records plus their objects, then moves the
    remote's ref last — a push that dies halfway leaves the remote's old
    tip intact. Branch pushes are fast-forward only: a remote tip that
    is not an ancestor refuses with the fetch-first guidance, and a tip
    the local store cannot verify at all refuses the same way; `--force`
    (or `-f`, anywhere in the argument list like git) overwrites and
    says `(forced update)`. Tags travel through the same object copy and
    are immutable by convention: a tag the remote holds elsewhere
    refuses without `--force`.
  - Pushing the branch a remote has **checked out** works like git's
    `receive.denyCurrentBranch=updateInstead`: the push refuses while
    that checkout is dirty (its index not matching its HEAD, or
    uncommitted edits on any path the push would touch — the refusal
    names the file), and once clean the pushed tree materializes on the
    remote's disk and its index is rewritten to match, so nothing on
    that side goes stale.
  - **`fetch [remote]`** walks the remote's history the other way —
    reading its commit records without copying them first — brings the
    missing objects in, records each branch tip under
    `.mygit/refs/remotes/<remote>/<branch>`, and prints git-style
    `From <path>` / `old..new  branch -> remote/branch` lines only when
    something actually moved. No argument fetches every configured
    remote. The working tree and the local branches are never touched.
  - **`pull <remote> [branch]`** is fetch plus the merge engine: the
    branch comes from the argument or the remote's HEAD, and the fetched
    tip merges through the exact `merge_commit` machinery `mygit merge`
    runs — a branch that is behind fast-forwards, diverged histories
    auto-merge with two parents under `Merge branch 'origin/master'`,
    and touching edits surface as the familiar markers with
    `origin/master` as the theirs label, resolvable and abortable like
    any merge.
- Help documents all four commands, bash completion offers them and
  completes remote names from the table.
- 70 new checks (507 → 577): the remote table round-trip and its
  validations, push to an unborn remote as a new branch with the checkout
  synced, fast-forward and up-to-date pushes, the dirty-checkout and
  staged-index refusals leaving the remote's work untouched, the
  fetch-first refusal, quiet fetches, fetch into tracking refs, pull
  fast-forwarding / auto-merging with two parents / conflicting with
  markers, tag pushes with the immutability refusal and the forced move,
  loud forced branch pushes syncing the checkout, remote remove clearing
  its tracking refs, and clone dropping the remote table.

## [1.14.0] - 2026-12-04

### Added

- **`cherry-pick <hash|tag>`** — the mirror of `revert`: where revert
  unwinds one commit's edits, cherry-pick carries them somewhere new —
  copying a fix from a feature branch onto `master` without merging the
  branch, or back-porting one to an older line. The three-way merge
  engine runs with its roles remapped (base = the picked commit's
  parent, ours = HEAD, theirs = the picked commit), so exactly that
  commit's edits land on top of the current tree: one-sided adds,
  deletes and edits apply straight through, independent edits around
  them combine through the textual merge, and touching edits leave
  git-style markers. Paths the commit never touched keep whatever HEAD
  carries — the `base == theirs` guard means a file HEAD never saw is
  out of scope, not "deleted".
- A clean pick auto-commits hook-free (like the merge commit) under the
  original message with git's provenance trailer flattened to the single
  line this commit format holds: `<message> (cherry picked from <hash>)`.
  Picking a commit HEAD already carries reports `Nothing to pick` and
  exits 1 instead of duplicating anything, and a merge commit is picked
  through `-m 1`/`-m 2` with the same refusal contract revert keeps.
- A conflicted pick writes the shared `conflicts` file plus one new
  piece of state, `.mygit/CHERRY_PICK_HEAD` (the picked commit id).
  `status` announces the state (`You are currently cherry-picking commit
  <hash>.`), lists the `Unmerged paths:` section and points at
  `commit -m`; the resolution commit is single-parent and clears the
  marker on its way out. **`cherry-pick --abort`** backs the whole pick
  out — HEAD's snapshot returns, files the pick brought in leave the
  disk, the marker goes with them — and refuses both when no pick is in
  progress and when the tree carries changes the pick did not put there,
  so nothing unrelated is ever discarded. `clone` leaves the marker
  behind like every other piece of runtime state.
- Help documents both forms, bash completion offers `--abort`, `-m`,
  tags and branches after `cherry-pick`, and the guard rails match the
  family: dirty tree refused, bad revision refused, `-m` on a non-merge
  refused, a second cherry-pick refused while one is unresolved.

### Tests

- 50 new checks (457 → 507): a clean pick landing exactly the picked
  edit on top of independent branch work (content, message trailer,
  single parent, exactly one new commit, clean tree), re-picking an
  applied edit and a fully-applied delete both reporting
  `Nothing to pick`, add and delete picks materializing and removing the
  file, a merge commit refusing without `-m`, `-m 3` as a usage error,
  `-m 2` carrying the other parent's work across with the merge message
  kept, a conflicted pick through markers, `Unmerged paths:`, the
  status announcement and the mid-conflict commit refusal, `--abort`
  restoring the branch's line and clearing state (plus its no-op
  refusal), the resolution commit leaving no `CHERRY_PICK_HEAD` and no
  `conflicts` behind, and every guard (dirty tree, bad revision, `-m`
  on a non-merge).

## [1.13.0] - 2026-12-03

### Added

- **`grep <pattern> [path-prefix]`** — the daily-loop question "where does
  this string live now?" answered in one command. A literal, case-sensitive
  fixed-string search — plain substring, never a regex, so the tool stays
  dependency-free and the semantics predictable — over the bytes of every
  tracked file in the working tree. The index decides what "tracked" means,
  so ignored and untracked files are never searched; a tracked path missing
  from disk (its deletion not staged yet) is skipped rather than searched
  in HEAD.
- Output in git's shape: `<path>:<line>:<text>` with 1-based line numbers,
  one report per matching line however often the pattern repeats inside it.
  A file holding a NUL byte anywhere counts as binary: one
  `Binary file <path> matches` verdict instead of an opaque dump, and the
  verdict still exits 0. The optional path prefix (`mygit grep TODO src/`)
  narrows the walk to the paths that start with it.
- The scriptable contract: exit 0 when anything matched, exit 1 when the
  walk came back empty, so `mygit grep needle >/dev/null || echo missing`
  just works. An empty pattern is refused up front — it would match every
  line — and the refusal explains why. Colors follow the house rule: cyan
  path, yellow line number, bold needle when stdout is a terminal, plain
  `path:line:text` in pipes and CI logs.
- The engine (`include/Grep.hpp`, `src/Grep.cpp`) is a pure function over
  bytes with no callbacks to the store; the command layer is guards plus
  the index walk. `mygit help` documents the new form, bash completion
  lists it, and grep works before the first commit — the index alone is
  enough.

### Tests

- 29 new checks (428 → 457): `path:line:text` hits with per-line numbers,
  plain and spaced literals, mid-line substrings, the binary verdict named
  once with its bytes hidden and a needle that exists only inside binary
  bytes, case sensitivity, nothing-matched silence with exit 1, path
  prefix filtering (hits inside, siblings out, no-match prefix), untracked
  and ignored files never searched, a tracked file missing from disk
  skipped, per-line occurrence collapsing, grep before the first commit,
  colors off in pipes and on under `MYGIT_COLOR=always`, and every guard
  (missing pattern, empty pattern) with help documenting the form.

## [1.12.0] - 2026-12-03

### Added

- **`revert <hash|tag>`** — the inverse-commit command, built on the
  existing three-way merge with its roles remapped: the base is the
  commit being undone, ours is HEAD, theirs is that commit's parent, so
  exactly the undone commit's edits unwind on top of the current tree —
  never the whole file. A commit that added a file un-adds it; a commit
  that deleted a file restores it; a commit that edited a line re-winds
  that line while HEAD's later independent edits survive the merge.
- **`revert -m 1 <merge>`** — a merge commit refuses without `-m` and
  takes `-m 1` or `-m 2` to pick which parent line survives, git's
  contract kept; `-m` on a non-merge is refused as a spelling mistake.
- **Conflicted reversals** reuse the merge's honest flow: git-style
  markers with theirs labeled `parent of <hash7>`, the shared
  `conflicts` file (no new on-disk format), the `Unmerged paths:`
  section in `status` — now pointing non-merge conflicts at
  `mygit commit -m` — and a resolution commit that is single-parent,
  so no merge-state files are involved. `commit` now refuses on any
  unresolved conflict, whichever flow produced it.
- Clean reversals auto-commit as `Revert "<msg>"` (hook-free, like the
  merge commit), print the per-file verdict (`Removed`, `Restored ... 
  from before the commit`, `Auto-merging`), and a reversal with nothing
  left to undo says so instead of committing an empty snapshot. Guards:
  dirty tree, mid-merge, bad revision, unborn branch — each with an
  actionable message.
- `mygit help` documents both revert forms.

### Tests

- 45 new checks (383 → 428): add/delete/edit reversals including over
  an independent later edit, the conflict flow through `add` and a
  single-parent `commit -m`, `-m 1`/`-m 2` on a merge commit and `-m 3`
  refused, reverting through a tag and a 4-char prefix, and every guard
  (dirty tree, bad revision, `-m` on a non-merge, the double revert
  that has nothing left to undo).

## [1.11.0] - 2026-12-03

### Added

- **Rename-aware merge** — a file renamed on one side of a diverged merge
  while the other side keeps editing it now merges instead of reporting a
  phantom delete/add conflict. Detection runs per side before the
  per-path loop: the base paths that side deleted pair against the paths
  that side added, scored with git's similarity idea (`200 * common /
  (lines_a + lines_b)` over the line-level LCS, identical contents a
  flat 100, threshold 50 — git's default) and paired one-to-one,
  strongest candidate first. The other side's edit then follows the
  rename: the new name receives a full three-way merge against the old
  path's base content — silently when only one side really touched the
  file, announced with `Auto-merging` when both did.
- The detector is its own store-agnostic engine (`include/Renames.hpp`,
  `src/Renames.cpp`), the same split as the diffing, merging and
  blaming engines: two candidate lists in, rename pairs out. Past the
  same 16M-cell ceiling diff uses, only exact copies pair — big files
  degrade to "not a rename" instead of a wild guess.
- Honest corners: a target the other side still holds under both names
  (their own independent add) never pairs — that case falls back to the
  plain add/add conflict instead of swallowing their copy. Both sides
  renaming one file to the same new name merges cleanly; to different
  names is a `CONFLICT (rename/rename)` with both versions left in the
  tree and in the index; a rename against a deletion of the old name is
  a `CONFLICT (rename/delete)`, the surviving version left in the tree.

### Changed

- `status` labels the two new unmerged kinds on the renamed path
  (`deleted by us:` / `deleted by them:`). A pure one-sided rename stays
  silent in merge output, like git.

### Tests

- 42 new checks (341 → 383): rename with edits on both sides, the
  silent one-sided rename, rename/rename with both names on disk and an
  abort that removes theirs, rename/delete in both directions with the
  resolution recording a two-parent commit, same-target renames merging
  clean, a rewrite past the similarity bar keeping the old conflict, and
  the independent-add collision refusing to pair.

## [1.10.0] - 2026-12-03

### Added

- **`blame <file> [rev]`** — per-line authorship: every line of the
  committed file printed with the newest commit whose version contains
  it (`<hash7> (<date> <minute>) <n>) <line>`, the line-number column
  right-aligned to the widest number, hashes painted like `log`'s when
  stdout is a terminal). The attribution is merge-aware: each side's
  edits credit the branch commits that wrote them, untouched lines keep
  their original authors, and only lines no parent carries — conflict
  resolutions — credit the merge commit itself. The optional revision
  (branch, tag, hash or a unique prefix) blames history as it stood at
  that point.
- **The blame engine** (`include/Blame.hpp`, `src/Blame.cpp`) is
  store-agnostic like the diffing and merging engines before it: it
  reads commits and blobs through two callbacks. The walk orders the
  reachable history children-before-parents (post-order DFS, reversed)
  so each commit's pending line set is complete when its turn comes, and
  carries two honest guard rails: identical blobs pass every line
  through untouched, and past the same 16M-cell ceiling diff uses, a
  parent edge degrades to "this commit rewrote the file".
- Blame reports committed content, like `git blame HEAD -- <file>`: a
  working tree that drifted gets a note on stderr pointing at `diff`,
  so pipes and captured output stay clean. Guards mirror the rest of
  the tool — untracked files, unknown revisions, unborn branches and
  pre-commit repositories all refuse with specific wording and nonzero
  exits.

### Changed

- `help`, the README command table, the shell completion command list
  and docs/ARCHITECTURE.md's file table (which had drifted: the stash
  module was missing and several counts stale) all include the new
  command and the true module list.

### Tests

- 25 new checks (316 → 341): linear attribution, the ten-line number
  column, blaming at a hash and at a tag, a file born mid-history,
  merge attribution on both sides, the conflict-resolution line
  belonging to the merge commit, guards and exit codes, and the
  stderr/stdout split of the drift note. One of them caught a real
  bug before it could ship: identical blobs on a parent edge produced
  an empty diff op list, which read as "nothing shared" and would have
  credited untouched files to whichever commit sat nearest HEAD.

## [1.9.0] - 2026-12-03

### Added

- **Directory-aware `add`** (the most-typed command in real git, until
  now the only way to stage was naming every file): `mygit add src`
  stages every file under `src/`, `mygit add .` stages the whole tree,
  and `-A`/`--all` alias `.`. Paths land in the index relative to the
  repository root with `/` separators — the same spelling `status`,
  commits and checkout already use — so nested files materialize
  correctly across `checkout`, `clone` and `stash` on every platform.
  Ignored files are skipped quietly, like git's bulk adds; the object
  store is never walked into, at any depth, so a nested repository's
  own `.mygit/` cannot leak into the parent index; a directory that
  holds nothing stageable (empty, or fully ignored) refuses with an
  error instead of doing nothing silently. Bulk adds load and save the
  index once for the whole walk, not once per file.
- **`restore --staged <file>...`** — the other half of the staging
  loop: the index entry goes back to the HEAD version, and a newly
  staged file becomes untracked again, while the working tree never
  moves. Refuses on an unresolved merge conflict (resolve with `add`
  or back out with `merge --abort` — unstaging would hide the path
  from `status`'s Unmerged section while the merge state still points
  at it), reports `did not match any staged file` for unknown paths,
  and is idempotent for tracked files.
- **`add` and `restore` without arguments now explain themselves**
  (`'mygit add .' stages everything`, `'--staged' unstages instead`)
  and exit nonzero, instead of falling into the generic usage error.
- **`write_file` materializes parent directories on demand** — the
  first time `checkout`, `clone` or `restore` writes a nested path the
  containing directory is created; before this release a nested file
  could silently fail to appear. Zero extra syscalls on the common
  flat store write (the retry only runs when the open fails).

### Changed

- The single-file `add` path keeps its exact operation order; the
  benchmark shows no regression (`re-add-unchanged` stays at its
  documented level), and bulk adds get cheaper per file.

### Tests

- 50 new checks (266 → 316): directory adds (nested keys, dotfiles,
  `.`/`-A`/`--all`, trailing slash, quiet ignore handling, the nested
  store that must never leak in), nested-path materialization across
  `checkout` and `clone`, and every `restore --staged` path including
  the conflict refusal and both usage errors.

## [1.8.0] - 2026-12-02

### Added

- **`clone <src> [dst]`** (issue #8): copy an existing repository across
  local paths — the other half of the daily loop next to `init`. The
  store travels verbatim (objects, commits, branches, tags, HEAD), so
  history and commit ids survive byte for byte, including objects no ref
  points at; the working tree of the source's HEAD is materialized, so
  the clone is immediately usable: `status` clean, `log` intact,
  branches and tags listed, new commits land normally.
- **Runtime state stays behind**, like git: a mid-merge source stays
  mid-merge there — the clone starts with no `MERGE_HEAD`, no conflicts
  file, no stash stack, an empty hooks dir and a fresh index regenerated
  from HEAD's tree.
- **git's destination rules**: `dst` defaults to the source's basename
  and refuses when it already exists non-empty; an existing *empty*
  directory is a legal destination. Detached HEADs travel as-is.
- Errors explain themselves and exit nonzero: missing source
  (`does not exist (no .mygit/ inside)`), occupied destination, and a
  name collision when no `dst` is given.
- The test suite grows from 239 to 266 checks: store/ref/tag identity
  across a clone (branch tips compared byte for byte), merge commits in
  history, tree materialization, committing inside the clone, the three
  error paths, the basename default, and the mid-merge source cloning
  clean while the source keeps its state.

### Fixed

- **`status` on Windows listed the store as untracked**: the untracked
  scan skipped `./.mygit` by string comparison, which only works on the
  POSIX spelling — Windows paths arrive as `.\.mygit\HEAD` and were
  reported as untracked files, on every `status` run in a repository.
  The skip now compares path components, and untracked names are
  normalized to the `/` separators the index uses. Found by the clone
  battery's first clean-status check, which is the only one that pins
  untracked output on Windows.

## [1.7.0] - 2026-12-02

### Added

- **Git-style hooks**: `mygit init` now creates
  `.mygit/hooks/`, and every explicit commit passes through two optional
  scripts. `pre-commit` runs after the staging checks and before any
  state is written — exit 0 lets the commit through, anything else vetoes
  it with the hook's own output as the only explanation, exactly like
  git. `post-commit` fires after a success; its exit code is ignored.
- **POSIX discipline**: an existing but non-executable `pre-commit`
  refuses the commit with git's `error: cannot run ...` wording, so a
  half-installed hook never silently passes. Windows runs hooks through
  `sh` exactly like Git for Windows — the same POSIX scripts work there,
  and a missing `sh` refuses the commit instead of failing silently.
- **Faithful to git's hook scoping**: the auto-commit a clean
  `mygit merge` creates runs no hooks, while the `mygit commit` that
  concludes a conflicted merge does pass the gate. A vetoed commit
  writes nothing — no commit object, no HEAD move — and a veto during a
  merge-concluding commit leaves the merge in progress, so fixing the
  hook and re-running `mygit commit` concludes it with both parents.
- `help` now mentions the hooks, and docs gained a Hooks section
  (docs/CONFIGURATION.md) with a four-line lint-gate example.
- The test suite grows from 219 to 239 checks (237 on Windows, where the
  exec-bit refusal is meaningless): veto, pass-through,
  output visibility, the non-executable refusal, post-commit
  fire-and-forget, the merge auto-commit staying hook-free, and the
  merge-concluding veto leaving `.mygit/MERGE_HEAD` intact for a retry.

## [1.6.0] - 2026-12-02

### Added

- **`stash`** (from the README roadmap): park the tracked working tree and
  reset to HEAD in one step, then bring the changes back later. Each entry
  is a real commit object — parent = HEAD at save time, message
  `WIP on <branch>: <hash> <subject>` — so stash entries ride the same
  object store as commits and stay invisible to `log` (they are
  unreachable from HEAD). The stack lives in `.mygit/stash`, newest first.
- `stash list`, `stash pop`, `stash apply` and `stash drop` manage the
  stack: pop drops the entry after a clean apply, apply always keeps it,
  and both refuse on an empty stack with a nonzero exit.
- **Pop runs on the three-way merge engine** (v1.5's, with git's own
  labels): base = the stash's parent snapshot, ours = the current working
  tree, theirs = the parked tree. A tree that moved since the stash
  auto-merges (`Auto-merging <path>`), touching edits leave
  `<<<<<<< Updated upstream ... >>>>>>> Stashed changes` markers, a
  conflicted pop exits nonzero and keeps the entry for another try, and
  deletions/modify-delete cases resolve like a merge does.
- A pre-check refuses the whole pop upfront when an untracked file would
  be overwritten, so a refused pop never half-applies.
- Guards: save and pop are refused while a merge is in progress, and a
  corrupt stash entry reports itself instead of crashing.
- The test suite grows from 182 to 219 checks: park/reset round trips,
  staged new files and deletions parking, pop on a diverged tree,
  conflict markers and kept entries, apply/drop semantics, the
  untracked-impostor refusal, and the mid-merge state-machine guard. The
  full suite also runs sanitizer-clean under ASan + UBSan, now a
  permanent CI job.

## [1.5.0] - 2026-12-02

### Added

- **Three-way merge** (issue #7): diverged branches now merge instead of
  being refused. The merge base is the closest common ancestor of the two
  tips, found by walking every parent edge — including both parents of
  earlier merge commits. Each path is resolved against base/ours/theirs:
  identical content stays, one-sided edits and deletions apply, and both
  sides edited differently go through a line-level three-way merge built
  on the existing LCS engine. A clean merge stages the result and commits
  it automatically as `Merge branch '<name>'` with two parents.
- **Conflict handling** like git's: touching edits leave
  `<<<<<<< HEAD ... ======= ... >>>>>>> <branch>` markers around each
  conflicting cluster while the rest of the file stays merged, the merge
  exits nonzero, and `status` gains an **Unmerged paths:** section with
  per-side labels (`both modified:`, `deleted by us:`, `deleted by them:`).
  A conflicted merge writes `.mygit/MERGE_HEAD` and `.mygit/conflicts`;
  `mygit add` (or `mygit rm`) marks a path resolved, and `mygit commit`
  records the two-parent merge commit once every path is resolved.
- **`merge --abort`**: restores the pre-merge tree and clears the state.
  It refuses when the tree carries changes unrelated to the merge, rather
  than quietly discarding them.
- `merge --abort` and branch names complete in bash; the help text
  documents both merge forms.
- Guards: `checkout` refuses while a merge is in progress, a second
  `merge` is refused until the first concludes or aborts, and — fixing a
  v1.3 gap — **every** merge (fast-forward included) now refuses over a
  dirty working tree instead of overwriting unstaged work.
- The test suite grows from 123 to 182 checks: auto-merge of separated
  edits, conflict markers and exit codes, resolution via `add` and `rm`,
  `--abort` semantics, modify/delete and add/add conflicts, identical
  edits collapsing, unrelated-histories refusal (against a hand-built
  second root), the dirty-tree guard, and merge-base lookups that walk
  through earlier merge commits.

### Changed

- **Commit records may carry a second parent line** (merge commits only),
  written right after the first parent. Loaders tell parent lines from
  the timestamp by shape (64 hex chars; the ISO date always contains
  `-`), so v1.4 records read unchanged. The commit id input becomes
  `parent + second_parent + message + timestamp + files` — with an empty
  second parent that is byte-identical to the v1.4 input, so existing
  histories keep their ids.
- `log` walks **both** parents of every merge commit, reports each commit
  once, and orders by date (ISO timestamps sort as strings; ids break
  ties). Non-oneline `log` prints a `Merge:   <id> <id>` line for merge
  commits, and `show` prints the second parent like git's `parent` line.
- History is a graph now, not a walk: `is_ancestor()` and the new
  `merge_base()` traverse every parent edge, so `branch -d` stays safe
  on branches merged through a merge commit.

## [1.4.0] - 2026-12-02

### Added

- `checkout -b <name>`: create a branch at HEAD and switch to it in one
  step, the way `git checkout -b` works. It writes no files, so unlike a
  plain checkout it carries unstaged edits over instead of refusing them.
- `tag -d <name>`: delete a tag, symmetric with `branch -d`.
- `cat-file <hash>`: plumbing that dumps the raw bytes of an object or a
  commit record, by full hash or unique prefix — the tool behind the
  "everything is plain text" claim, and the quickest way to inspect the
  store against docs/INTERNALS.md.
- `scripts/benchmark.py` and [docs/BENCHMARKS.md](docs/BENCHMARKS.md): a
  reproducible benchmark harness — nine everyday scenarios over a
  deterministic 300-file tree, a fresh repository per run, medians
  reported — plus the measured numbers and the same workload run against
  git as a same-machine reference.
- Developer documentation: [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)
  (code structure and command flows, with Mermaid diagrams),
  [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md) (build systems, test
  conventions, the add-a-command walkthrough, release process),
  [docs/CONFIGURATION.md](docs/CONFIGURATION.md) (`MYGIT_COLOR`,
  `.mygitignore` syntax, completion) and [docs/FAQ.md](docs/FAQ.md)
  (design decisions). The README links all of them from a documentation
  table, and the bash completion learns `cat-file`, `checkout -b` and
  `tag -d`.
- `diff` groups edits into git-style hunks: `@@ -a,b +c,d @@` headers,
  three unchanged lines of context around each edit, hunks merged when
  their context would touch. Headers render cyan on a terminal; the
  unchanged middle of a large file no longer floods the output.

### Changed

- Every command now reports success or failure to the shell: refusals
  (a missing file, an unknown hash, a diverged merge, a duplicate ref,
  a commit with nothing staged) exit nonzero instead of just printing.
  The suite gained `expect_ok`/`expect_fail` assertions to pin that
  contract. `status`, `diff` and a clean `log` still exit 0.
- "Nothing to commit" now exits 1, matching git's convention for a
  commit with an empty or unchanged staging area.
- Commit timestamps are stored as ISO-8601 with microsecond precision
  (`2026-12-02 09:41:23.123456`) instead of a locale-dependent `ctime()`
  string; `log` and `show` print the same value, and the date is now
  locale independent and sorts naturally.

### Fixed

- Two commits that shared parent, message and tree and landed inside the
  same wall-clock second collided onto one id, the second overwriting the
  first in `.mygit/commits/` (issue #6). The id now folds in the
  microsecond timestamp, closing that window; the suite replays the exact
  rewind-and-recommit scenario to pin the fix.
- Release checksum files carried an `out/` path prefix, so `sha256sum -c`
  failed in the download directory. The release workflow writes bare
  filenames now, and the v1.3.0 checksum assets were regenerated.
- The android release binary linked libc++ dynamically and needed
  `libc++_shared.so`, which stock Android and a fresh Termux install do not
  provide. Release builds pass `-static-libstdc++` now (the Makefile gained
  an `LDFLAGS` variable to carry it), and the v1.3.0 asset was rebuilt —
  the binary depends on bionic (libc/libm/libdl) only.

## [1.3.0] - 2026-11-30

### Added

- Branches: `mygit branch [name]`, `branch -d`/`-D`, and `checkout <branch>`.
  HEAD is symbolic now (`ref: refs/heads/master`), so commits land on a ref
  instead of rewriting HEAD, and `status` reports the real branch instead of
  a hardcoded `master`.
- Fast-forward `merge`: the current branch slides up to another branch's tip
  when that is a descendant. Diverged histories are refused loudly — there
  is no three-way merge to fake.
- Lightweight tags: `mygit tag <name> [<hash>]`; `checkout` and `show`
  resolve tag names.
- `restore <file>`: discard unstaged edits by rewriting the file from HEAD.
- A real `rm <file>`: deletes the file and stages the deletion (visible
  under "Changes to be committed"), refusing when the file differs from the
  index. `rm --cached` keeps its old meaning.
- `.mygitignore`: one pattern per line, `*`/`?` globs, comments, directory
  patterns with a trailing `/`. Ignored paths cannot be staged and are
  hidden from `status`.
- `status` now lists untracked files — a walk of the working tree minus
  tracked, staged and ignored paths.
- Checkout guards unstaged work: switching to a branch, tag or commit with
  dirty tracked files refuses instead of overwriting them.
- Colors for `log`, `status`, `diff` and the commit line, emitted only when
  stdout is a terminal; `MYGIT_COLOR=always|never` overrides the detection.
- Release builds for four platforms: linux-x86_64, windows-x86_64 (MinGW),
  macos-arm64 and android-arm64 (NDK, API 26), each with a sha256 checksum.
- MSVC joins CI as a compile check; the suite now also runs on macOS and
  MinGW, with the sha256 helper falling back to `shasum`/`openssl` there.

### Changed

- HEAD files written by 1.2 (a bare commit id) still work: they read as a
  detached HEAD, and `branch` + `checkout` re-attaches from there. New
  repositories start with `ref: refs/heads/master`.
- `checkout <hash>` from a branch no longer moves the branch; it detaches,
  like git. Previously the only branch implicitly slid back in time.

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
