#!/usr/bin/env bash
# End-to-end smoke test for mygit. Expects the binary path as the first
# argument (defaults to ./mygit). Everything runs in a throwaway directory.
set -u

MYGIT="${1:-./mygit}"
MYGIT="$(cd "$(dirname "$MYGIT")" && pwd)/$(basename "$MYGIT")"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
cd "$WORK"

pass=0
fail=0
check() { # check <description> <expected-substring> <actual-output>
    if [[ "$3" == *"$2"* ]]; then
        pass=$((pass + 1))
    else
        fail=$((fail + 1))
        echo "FAIL: $1"
        echo "  expected to contain: $2"
        echo "  got:                 $3"
    fi
}

check_empty() { # check_empty <description> <actual-output>
    if [[ -z "$2" ]]; then
        pass=$((pass + 1))
    else
        fail=$((fail + 1))
        echo "FAIL: $1"
        echo "  expected empty output, got: $2"
    fi
}

check_file() { # check_file <description> <path>
    if [[ -f "$2" ]]; then
        pass=$((pass + 1))
    else
        fail=$((fail + 1))
        echo "FAIL: $1 (missing: $2)"
    fi
}

check_missing() { # check_missing <description> <path>
    if [[ ! -e "$2" ]]; then
        pass=$((pass + 1))
    else
        fail=$((fail + 1))
        echo "FAIL: $1 (unexpectedly exists: $2)"
    fi
}

# outside a repository the tool should refuse to work
out=$("$MYGIT" status 2>&1); check "status outside a repo" "not a MyGit repository" "$out"
out=$("$MYGIT" log 2>&1);     check "log outside a repo" "not a MyGit repository" "$out"

"$MYGIT" init >/dev/null
out=$("$MYGIT" init 2>&1); check "double init rejected" "already exists" "$out"

out=$("$MYGIT" version 2>&1); check "version prints" "mygit 1." "$out"
out=$("$MYGIT" --version 2>&1); check "--version alias" "mygit 1." "$out"

echo "hello mygit" > hello.txt
echo "v1 line" > notes.txt

out=$("$MYGIT" add hello.txt notes.txt 2>&1)
check "multi-file add" "Staged file: notes.txt" "$out"

# the object store must use real sha256: the staged object file for
# hello.txt has to be named exactly like the sha256 of its content
expected_hash=$(printf 'hello mygit\n' | sha256sum | cut -d' ' -f1)
check_file "sha256 object naming" ".mygit/objects/$expected_hash"

out=$("$MYGIT" add ghost.txt 2>&1); check "missing file rejected" "not found" "$out"

out=$("$MYGIT" commit -m "first snapshot" 2>&1)
check "commit reports file count" "2 files" "$out"
check "commit reports bytes" "bytes" "$out"

out=$("$MYGIT" commit -m "empty attempt" 2>&1)
check "identical commit rejected" "Nothing to commit" "$out"

echo "v2 line" > notes.txt

# unstaged diff shows the edit before it is staged
out=$("$MYGIT" diff 2>&1)
check "unstaged diff header" "diff -- notes.txt" "$out"
check "unstaged diff removal" "-v1 line" "$out"
check "unstaged diff addition" "+v2 line" "$out"

"$MYGIT" add notes.txt >/dev/null

# after staging, the unstaged diff is quiet, the staged one shows the edit
out=$("$MYGIT" diff 2>&1); check_empty "staged edit left unstaged diff" "$out"
out=$("$MYGIT" diff --staged 2>&1)
check "staged diff shows change" "+v2 line" "$out"

out=$("$MYGIT" commit -m "second snapshot" 2>&1)
check "second commit" "second snapshot" "$out"

# partial-line change: untouched lines must survive as context
printf 'one\ntwo\nthree\n' > multi.txt
"$MYGIT" add multi.txt >/dev/null
"$MYGIT" commit -m "add multi" >/dev/null
printf 'one\nTWO\nthree\n' > multi.txt
out=$("$MYGIT" diff 2>&1)
check "diff keeps unchanged context" " one" "$out"
check "diff marks removals" "-two" "$out"
check "diff marks additions" "+TWO" "$out"

out=$("$MYGIT" log --oneline 2>&1)
check "oneline log shows newest" "add multi" "$out"
check "oneline log shows oldest" "first snapshot" "$out"

out=$("$MYGIT" show HEAD 2>&1)
check "show resolves HEAD" "commit " "$out"
check "show prints message" "Message: add multi" "$out"
check "show lists files" "Files:" "$out"

# rm --cached drops the entry from the index, file stays on disk
echo "scratch" > extra.txt
"$MYGIT" add extra.txt >/dev/null
out=$("$MYGIT" rm --cached extra.txt 2>&1); check "rm --cached unstages" "Unstaged" "$out"
out=$("$MYGIT" status 2>&1); check "unstage reaches status" "nothing to commit" "$out"
check_file "rm --cached keeps the file" "extra.txt"
out=$("$MYGIT" rm --cached extra.txt 2>&1); check "rm of unstaged file rejected" "is not staged" "$out"
out=$("$MYGIT" rm extra.txt 2>&1); check "plain rm refused" "refusing to touch working files" "$out"

echo "unsaved edit" >> hello.txt
out=$("$MYGIT" status 2>&1)
check "status detects unstaged edit" "Changes not staged for commit" "$out"

first_hash=$("$MYGIT" log --oneline | tail -1 | awk '{print $2}')
"$MYGIT" checkout "$first_hash" >/dev/null
out=$(cat notes.txt); check "checkout restores old content" "v1 line" "$out"
check_missing "checkout removes later files" "multi.txt"
out=$("$MYGIT" log --oneline 2>&1); check "HEAD moved back" "first snapshot" "$out"

out=$("$MYGIT" checkout deadbeef 2>&1); check "unknown hash rejected" "not found" "$out"

out=$("$MYGIT" help 2>&1); check "help lists commands" "checkout" "$out"

echo
echo "passed: $pass, failed: $fail"
[[ $fail -eq 0 ]]
