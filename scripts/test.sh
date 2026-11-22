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

# outside a repository the tool should refuse to work
out=$("$MYGIT" status 2>&1); check "status outside a repo" "not a MyGit repository" "$out"
out=$("$MYGIT" log 2>&1);     check "log outside a repo" "not a MyGit repository" "$out"

"$MYGIT" init >/dev/null
out=$("$MYGIT" init 2>&1); check "double init rejected" "already exists" "$out"

echo "hello mygit" > hello.txt
echo "v1 line" > notes.txt

out=$("$MYGIT" add hello.txt notes.txt 2>&1)
check "multi-file add" "Staged file: notes.txt" "$out"

out=$("$MYGIT" add ghost.txt 2>&1); check "missing file rejected" "not found" "$out"

out=$("$MYGIT" commit -m "first snapshot" 2>&1)
check "commit reports file count" "2 files" "$out"
check "commit reports bytes" "bytes" "$out"

out=$("$MYGIT" commit -m "empty attempt" 2>&1)
check "identical commit rejected" "Nothing to commit" "$out"

echo "v2 line" > notes.txt
"$MYGIT" add notes.txt >/dev/null
out=$("$MYGIT" commit -m "second snapshot" 2>&1)
check "second commit" "second snapshot" "$out"

out=$("$MYGIT" log --oneline 2>&1)
check "oneline log shows newest" "second snapshot" "$out"
check "oneline log shows oldest" "first snapshot" "$out"

echo "unsaved edit" >> hello.txt
out=$("$MYGIT" status 2>&1)
check "status detects unstaged edit" "Changes not staged for commit" "$out"

first_hash=$("$MYGIT" log --oneline | tail -1 | awk '{print $2}')
"$MYGIT" checkout "$first_hash" >/dev/null
out=$(cat notes.txt); check "checkout restores old content" "v1 line" "$out"
out=$("$MYGIT" log --oneline 2>&1); check "HEAD moved back" "first snapshot" "$out"

out=$("$MYGIT" checkout deadbeef 2>&1); check "unknown hash rejected" "not found" "$out"

out=$("$MYGIT" help 2>&1); check "help lists commands" "checkout" "$out"

echo
echo "passed: $pass, failed: $fail"
[[ $fail -eq 0 ]]
