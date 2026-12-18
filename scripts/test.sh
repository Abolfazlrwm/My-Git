#!/usr/bin/env bash
# End-to-end smoke test for mygit. Expects the binary path as the first
# argument (defaults to ./mygit). Everything runs in a throwaway directory.
set -u

MYGIT="${1:-./mygit}"
MYGIT="$(cd "$(dirname "$MYGIT")" && pwd)/$(basename "$MYGIT")"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
cd "$WORK"
export MYGIT_COLOR=never

# the exec-bit refusal is a POSIX concept: git-bash's sh runs scripts
# regardless of the emulated bit, so those two checks are Linux/macOS only
case "$(uname -s)" in
    MINGW* | MSYS* | CYGWIN*) windows=1 ;;
    *) windows=0 ;;
esac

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

check_dir() { # check_dir <description> <path>
    if [[ -d "$2" ]]; then
        pass=$((pass + 1))
    else
        fail=$((fail + 1))
        echo "FAIL: $1 (missing dir: $2)"
    fi
}

expect_fail() { # expect_fail <description> <exit-code>
    if [[ "$2" -ne 0 ]]; then
        pass=$((pass + 1))
    else
        fail=$((fail + 1))
        echo "FAIL: $1 (expected a nonzero exit, got 0)"
    fi
}

expect_ok() { # expect_ok <description> <exit-code>
    if [[ "$2" -eq 0 ]]; then
        pass=$((pass + 1))
    else
        fail=$((fail + 1))
        echo "FAIL: $1 (expected exit 0, got $2)"
    fi
}

# sha256 of stdin, portable: coreutils on Linux, shasum on macOS,
# openssl as a last resort
sha256_stdin() {
    if command -v sha256sum >/dev/null 2>&1; then
        sha256sum | cut -d' ' -f1
    elif command -v shasum >/dev/null 2>&1; then
        shasum -a 256 | cut -d' ' -f1
    else
        openssl dgst -sha256 -r | cut -d' ' -f1
    fi
}

# outside a repository the tool should refuse to work
out=$("$MYGIT" status 2>&1); check "status outside a repo" "not a MyGit repository" "$out"
out=$("$MYGIT" log 2>&1);     check "log outside a repo" "not a MyGit repository" "$out"

"$MYGIT" init >/dev/null
check_file "init creates the store" ".mygit/HEAD"
check_dir "init creates refs/heads" ".mygit/refs/heads"
check_dir "init creates tags" ".mygit/tags"
check_dir "init creates the hooks dir" ".mygit/hooks"
out=$(cat .mygit/HEAD); check "HEAD is symbolic" "ref: refs/heads/master" "$out"

out=$("$MYGIT" init 2>&1); check "double init rejected" "already exists" "$out"

out=$("$MYGIT" version 2>&1); check "version prints" "mygit 1." "$out"
out=$("$MYGIT" --version 2>&1); check "--version alias" "mygit 1." "$out"

echo "hello mygit" > hello.txt
echo "v1 line" > notes.txt

out=$("$MYGIT" add hello.txt notes.txt 2>&1)
check "multi-file add" "Staged file: notes.txt" "$out"

# the object store must use real sha256: the staged object file for
# hello.txt has to be named exactly like the sha256 of its content
expected_hash=$(printf 'hello mygit\n' | sha256_stdin)
check_file "sha256 object naming" ".mygit/objects/$expected_hash"

out=$("$MYGIT" add ghost.txt 2>&1); check "missing file rejected" "not found" "$out"

out=$("$MYGIT" commit -m "first snapshot" 2>&1)
check "commit reports file count" "2 files" "$out"
check "commit reports bytes" "bytes" "$out"
check "commit names the branch" "[master" "$out"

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
"$MYGIT" restore multi.txt >/dev/null   # clean up before switching around

out=$("$MYGIT" log --oneline 2>&1)
check "oneline log shows newest" "add multi" "$out"
check "oneline log shows oldest" "first snapshot" "$out"

out=$("$MYGIT" show HEAD 2>&1)
check "show resolves HEAD" "commit " "$out"
check "show prints message" "Message: add multi" "$out"
check "show lists files" "Files:" "$out"

# ---- hunk headers -------------------------------------------------------
# two edits far apart must land in two separate hunks with git-style
# '@@ -a,b +c,d @@' headers, and the untouched middle must be skipped
: > big.txt
i=1
while [ "$i" -le 40 ]; do
    printf 'line%02d\n' "$i" >> big.txt
    i=$((i + 1))
done
"$MYGIT" add big.txt >/dev/null
"$MYGIT" commit -m "forty lines" >/dev/null
awk 'NR==1{print "EDIT head"; next} NR==40{print "EDIT tail"; next} {print}' big.txt > big.txt.new
mv big.txt.new big.txt
out=$("$MYGIT" diff 2>&1)
check "diff emits hunk headers" "@@ -" "$out"
hunks=$(grep -c '^@@ ' <<<"$out"); check "far edits make two hunks" "2" "$hunks"
check "first hunk header is exact" "@@ -1,4 +1,4 @@" "$out"
check "second hunk header is exact" "@@ -37,4 +37,4 @@" "$out"
middle=$(grep -c 'line20' <<<"$out"); check "unchanged middle is omitted" "0" "$middle"
tail5=$(grep -c 'line05' <<<"$out"); check "context clipped at three lines" "0" "$tail5"

# a single edit in a short file yields exactly one hunk, git-formatted
"$MYGIT" add big.txt >/dev/null
"$MYGIT" commit -m "edit the ends" >/dev/null
printf 'alpha\nbravo\ncharlie\ndelta\necho\n' > small.txt
"$MYGIT" add small.txt >/dev/null
"$MYGIT" commit -m "five lines" >/dev/null
awk 'NR==3{print "CHARLIE"; next} {print}' small.txt > small.txt.new
mv small.txt.new small.txt
out=$("$MYGIT" diff 2>&1)
check "small file keeps one full-context hunk" "@@ -1,5 +1,5 @@" "$out"
hunks=$(grep -c '^@@ ' <<<"$out"); check "single edit yields one hunk" "1" "$hunks"

# colors are real SGR codes when MYGIT_COLOR=always, nothing in pipes
out=$(MYGIT_COLOR=always "$MYGIT" diff 2>&1 | cat -v)
check "colored diff paints removals red" "^[[31m-charlie" "$out"
check "colored diff paints additions green" "^[[32m+CHARLIE" "$out"
check "colored diff paints hunk headers cyan" "^[[36m@@" "$out"
out=$(MYGIT_COLOR=never "$MYGIT" diff 2>&1 | cat -v)
escapes=$(grep -c '\^\[' <<<"$out"); check "never mode prints no escapes" "0" "$escapes"
"$MYGIT" add small.txt >/dev/null
"$MYGIT" commit -m "shout charlie" >/dev/null

# ---- timestamps and commit ids ------------------------------------------
# the stored date is ISO-8601 with microseconds, locale independent
out=$("$MYGIT" log 2>&1)
ts=$(grep -m1 '^Date:' <<<"$out" | sed 's/^Date: *//')
if [[ "$ts" =~ ^[0-9]{4}-[0-9]{2}-[0-9]{2}\ [0-9]{2}:[0-9]{2}:[0-9]{2}\.[0-9]{6}$ ]]; then
    pass=$((pass + 1))
else
    fail=$((fail + 1))
    echo "FAIL: commit date is ISO-8601 with microseconds"
    echo "  got: $ts"
fi

# the issue #6 repro: two commits that share parent, message and tree used
# to collide onto one id when both landed inside the same ctime() second.
# A subrepo keeps the replay hermetic.
mkdir collide && cd collide
"$MYGIT" init >/dev/null
echo one > f1.txt
"$MYGIT" add f1.txt >/dev/null
"$MYGIT" commit -m "same message" >/dev/null
parent=$("$MYGIT" log --oneline | head -1 | awk '{print $2}')
echo two > f2.txt
"$MYGIT" add f2.txt >/dev/null
"$MYGIT" commit -m "same message" >/dev/null
idA=$("$MYGIT" log --oneline | head -1 | awk '{print $2}')
"$MYGIT" checkout "$parent" >/dev/null   # detached, tree and index rewind
echo two > f2.txt
"$MYGIT" add f2.txt >/dev/null
"$MYGIT" commit -m "same message" >/dev/null
idB=$("$MYGIT" log --oneline | head -1 | awk '{print $2}')
stored=$(ls .mygit/commits | wc -l)
check "rewound identical commits stored apart" "3" "$stored"
if [[ "$idA" != "$idB" ]]; then
    pass=$((pass + 1))
else
    fail=$((fail + 1))
    echo "FAIL: commits with identical parent/message/tree collided on one id"
fi
cd ..
rm -rf collide

# rm --cached drops the entry from the index, file stays on disk
echo "scratch" > extra.txt
"$MYGIT" add extra.txt >/dev/null
out=$("$MYGIT" rm --cached extra.txt 2>&1); check "rm --cached unstages" "Unstaged" "$out"
out=$("$MYGIT" status 2>&1); check "unstage reaches status" "nothing added to commit" "$out"
check_file "rm --cached keeps the file" "extra.txt"
out=$("$MYGIT" rm --cached extra.txt 2>&1); check "rm of unstaged file rejected" "is not staged" "$out"

# a real rm deletes the file and stages the deletion
echo "tracked" > doomed.txt
"$MYGIT" add doomed.txt >/dev/null
"$MYGIT" commit -m "add doomed" >/dev/null
echo "edited locally" > doomed.txt
out=$("$MYGIT" rm doomed.txt 2>&1)
check "rm refuses local changes" "has changes staged" "$out"
check_file "rm refusal keeps the file" "doomed.txt"
"$MYGIT" restore doomed.txt >/dev/null
out=$("$MYGIT" rm doomed.txt 2>&1); check "rm removes the file" "Removed" "$out"
check_missing "rm deleted from disk" "doomed.txt"
out=$("$MYGIT" status 2>&1); check "rm stages the deletion" "deleted:    doomed.txt" "$out"
out=$("$MYGIT" rm never-added.txt 2>&1); check "rm of untracked file rejected" "not tracked" "$out"

echo "unsaved edit" >> hello.txt
out=$("$MYGIT" status 2>&1)
check "status detects unstaged edit" "Changes not staged for commit" "$out"

# checkout refuses to burn unsaved work, restore backs out of it
out=$("$MYGIT" checkout HEAD 2>&1)
check "dirty checkout refused" "unstaged changes" "$out"
out=$("$MYGIT" restore hello.txt 2>&1); check "restore brings back HEAD" "Restored" "$out"
out=$(cat hello.txt); check "restore content matches" "hello mygit" "$out"

"$MYGIT" checkout HEAD >/dev/null 2>&1; rc=$?
expect_fail "checkout cannot discard the staged deletion of doomed.txt" "$rc"
"$MYGIT" commit -m "finish staged deletion" >/dev/null
first_hash=$("$MYGIT" log --oneline | tail -1 | awk '{print $2}')
"$MYGIT" checkout "$first_hash" >/dev/null
out=$(cat notes.txt); check "checkout restores old content" "v1 line" "$out"
check_missing "checkout removes later files" "multi.txt"
out=$("$MYGIT" status 2>&1); check "status shows detached head" "HEAD detached at" "$out"

out=$("$MYGIT" checkout deadbeef 2>&1); check "unknown hash rejected" "not a branch" "$out"

# ---- branches ---------------------------------------------------------
"$MYGIT" checkout master >/dev/null
out=$("$MYGIT" branch dev 2>&1); check "branch created" "Created branch 'dev'" "$out"
out=$("$MYGIT" branch 2>&1)
check "branch lists current" "* master" "$out"
check "branch lists others" "  dev" "$out"
out=$("$MYGIT" branch dev 2>&1); check "duplicate branch rejected" "already exists" "$out"
out=$("$MYGIT" branch "bad name" 2>&1); check "invalid branch name rejected" "not a valid branch name" "$out"
out=$("$MYGIT" branch -d master 2>&1); check "deleting current branch refused" "branch you are on" "$out"

"$MYGIT" checkout dev >/dev/null
out=$("$MYGIT" status 2>&1); check "status follows the branch" "On branch dev" "$out"
echo "dev edit" >> notes.txt
"$MYGIT" add notes.txt >/dev/null
out=$("$MYGIT" commit -m "on dev" 2>&1); check "commit lands on branch" "[dev" "$out"

echo devfile > dev.txt
"$MYGIT" add dev.txt >/dev/null
"$MYGIT" commit -m "dev adds a file" >/dev/null
"$MYGIT" checkout master >/dev/null
check_missing "switching branches hides dev.txt" "dev.txt"
"$MYGIT" checkout dev >/dev/null
check_file "switching back restores dev.txt" "dev.txt"
"$MYGIT" checkout master >/dev/null

out=$("$MYGIT" merge dev 2>&1)
check "ff merge announces itself" "Fast-forward" "$out"
check_file "merge brought dev.txt over" "dev.txt"
out=$(cat .mygit/refs/heads/master); check "master ref moved" "$("$MYGIT" log --oneline | head -1 | awk '{print $2}')" "${out:0:7}"
out=$("$MYGIT" merge dev 2>&1); check "redundant merge is a no-op" "Already up to date" "$out"

out=$("$MYGIT" branch -d dev 2>&1); check "merged branch deletes" "Deleted branch 'dev'" "$out"
out=$("$MYGIT" checkout dev 2>&1); check "deleted branch is gone" "not a branch" "$out"

# ---- three-way merge: diverged branches now merge for real -------------
"$MYGIT" branch topic >/dev/null
"$MYGIT" checkout topic >/dev/null
echo topic > topic.txt
"$MYGIT" add topic.txt >/dev/null
"$MYGIT" commit -m "topic work" >/dev/null
"$MYGIT" checkout master >/dev/null
echo more > more.txt
"$MYGIT" add more.txt >/dev/null
"$MYGIT" commit -m "master moves on" >/dev/null
log_before=$("$MYGIT" log --oneline | wc -l)
"$MYGIT" merge topic >/dev/null 2>&1; rc=$?; expect_ok "diverged merge exits zero" "$rc"
check_file "merge brought topic.txt over" "topic.txt"
out=$("$MYGIT" log --oneline 2>&1)
check "merge commit in log" "Merge branch 'topic'" "$out"
check "both sides visible in log" "topic work" "$out"
log_after=$(grep -c '^\* ' <<<"$out")
# two entries appear: the merge commit and the previously invisible topic work
check "log lists every commit once" "$((log_before + 2))" "$log_after"
check_missing "clean merge leaves no MERGE_HEAD" ".mygit/MERGE_HEAD"
out=$("$MYGIT" status 2>&1); check "clean merge leaves tree clean" "nothing added to commit" "$out"
out=$("$MYGIT" branch -d topic 2>&1); check "branch reachable via second parent deletes" "Deleted branch 'topic'" "$out"
out=$("$MYGIT" show HEAD 2>&1)
parents=$(grep -c '^parent ' <<<"$out"); check "show prints two parents" "2" "$parents"
out=$("$MYGIT" log 2>&1); check "log names the merge parents" "Merge:   " "$out"

# ---- three-way merge: one file, separated edits -------------------------
printf 'a\nb\nc\nd\ne\nf\ng\nh\n' > shared.txt
"$MYGIT" add shared.txt >/dev/null
"$MYGIT" commit -m "shared base" >/dev/null
"$MYGIT" checkout -b side >/dev/null
printf 'a\nb\nSIDE-TOP\nd\ne\nf\ng\nh\n' > shared.txt
"$MYGIT" add shared.txt >/dev/null
"$MYGIT" commit -m "side edits the top" >/dev/null
"$MYGIT" checkout master >/dev/null
printf 'a\nb\nc\nd\ne\nf\nSIDE-BOTTOM\nh\n' > shared.txt
"$MYGIT" add shared.txt >/dev/null
"$MYGIT" commit -m "master edits the bottom" >/dev/null
out=$("$MYGIT" merge side 2>&1)
check "auto-merge announces the file" "Auto-merging shared.txt" "$out"
out=$(cat shared.txt)
check "auto-merge keeps their top edit" "SIDE-TOP" "$out"
check "auto-merge keeps our bottom edit" "SIDE-BOTTOM" "$out"
middle=$(sed -n '4p' shared.txt); check "auto-merge keeps untouched lines" "d" "$middle"
"$MYGIT" branch -d side >/dev/null

# ---- conflicts: markers, exit codes, resolution -------------------------
printf '1\n2\n3\n' > conflict.txt
"$MYGIT" add conflict.txt >/dev/null
"$MYGIT" commit -m "conflict base" >/dev/null
"$MYGIT" checkout -b rival >/dev/null
printf '1\nRIVAL\n3\n' > conflict.txt
"$MYGIT" add conflict.txt >/dev/null
"$MYGIT" commit -m "rival edit" >/dev/null
"$MYGIT" checkout master >/dev/null
printf '1\nMASTER\n3\n' > conflict.txt
"$MYGIT" add conflict.txt >/dev/null
"$MYGIT" commit -m "master edit" >/dev/null
"$MYGIT" merge rival >/dev/null 2>&1; rc=$?; expect_fail "conflicted merge exits nonzero" "$rc"
out=$("$MYGIT" merge rival 2>&1); check "second merge refused mid-merge" "already in progress" "$out"
out=$(cat conflict.txt)
check "ours marker present" "<<<<<<< HEAD" "$out"
check "separator present" "=======" "$out"
check "theirs marker present" ">>>>>>> rival" "$out"
check "ours content inside markers" "MASTER" "$out"
check "theirs content inside markers" "RIVAL" "$out"
check_file "conflict leaves MERGE_HEAD" ".mygit/MERGE_HEAD"
out=$("$MYGIT" status 2>&1)
check "status shows unmerged section" "Unmerged paths:" "$out"
check "status labels both modified" "both modified:" "$out"
out=$("$MYGIT" commit -m "too early" 2>&1); check "commit refused mid-conflict" "unresolved conflicts" "$out"
"$MYGIT" commit -m "too early" >/dev/null 2>&1; rc=$?; expect_fail "commit mid-conflict exits nonzero" "$rc"
out=$("$MYGIT" checkout rival 2>&1); check "checkout refused mid-merge" "merge is in progress" "$out"
printf '1\nBOTH\n3\n' > conflict.txt
"$MYGIT" add conflict.txt >/dev/null
out=$("$MYGIT" status 2>&1); check "resolved status prompts commit" "All conflicts fixed" "$out"
"$MYGIT" commit -m "combine both edits" >/dev/null 2>&1; rc=$?; expect_ok "commit after resolution exits zero" "$rc"
check_missing "concluded merge clears MERGE_HEAD" ".mygit/MERGE_HEAD"
out=$("$MYGIT" status 2>&1); check "concluded merge is clean" "nothing added to commit" "$out"
out=$("$MYGIT" show HEAD 2>&1); parents=$(grep -c '^parent ' <<<"$out"); check "resolution commit has two parents" "2" "$parents"
out=$("$MYGIT" log --oneline 2>&1); check "rival work visible after conclude" "rival edit" "$out"
"$MYGIT" branch -d rival >/dev/null

# ---- merge --abort -------------------------------------------------------
printf 'x\ny\nz\n' > abort.txt
"$MYGIT" add abort.txt >/dev/null
"$MYGIT" commit -m "abort base" >/dev/null
"$MYGIT" checkout -b breaker >/dev/null
printf 'x\nBREAKER\nz\n' > abort.txt
"$MYGIT" add abort.txt >/dev/null
"$MYGIT" commit -m "breaker edit" >/dev/null
"$MYGIT" checkout master >/dev/null
printf 'x\nMASTER\nz\n' > abort.txt
"$MYGIT" add abort.txt >/dev/null
"$MYGIT" commit -m "master abort edit" >/dev/null
"$MYGIT" merge breaker >/dev/null 2>&1
out=$("$MYGIT" merge --abort 2>&1); check "abort announces itself" "Merge aborted" "$out"
out=$(cat abort.txt)
check "abort restores our content" "MASTER" "$out"
markers=$(grep -c '<<<<<<<' <<<"$out"); check "abort removed the markers" "0" "$markers"
check_missing "abort clears MERGE_HEAD" ".mygit/MERGE_HEAD"
out=$("$MYGIT" status 2>&1); check "abort leaves tree clean" "nothing added to commit" "$out"
out=$("$MYGIT" merge --abort 2>&1); check "abort without a merge refused" "no merge in progress" "$out"
"$MYGIT" branch -D breaker >/dev/null

# ---- modify/delete and one-sided deletions ------------------------------
echo shared > md.txt
"$MYGIT" add md.txt >/dev/null
"$MYGIT" commit -m "md base" >/dev/null
"$MYGIT" checkout -b deleter >/dev/null
"$MYGIT" rm md.txt >/dev/null
"$MYGIT" commit -m "deleter removes md" >/dev/null
"$MYGIT" checkout master >/dev/null
echo "edited on master" > md.txt
"$MYGIT" add md.txt >/dev/null
"$MYGIT" commit -m "master edits md" >/dev/null
"$MYGIT" merge deleter >/dev/null 2>&1; rc=$?; expect_fail "modify/delete exits nonzero" "$rc"
out=$("$MYGIT" status 2>&1); check "modify/delete labeled by side" "deleted by them:" "$out"
check_file "modify/delete keeps our file" "md.txt"
out=$(cat md.txt); check "kept file holds our edit" "edited on master" "$out"
"$MYGIT" rm md.txt >/dev/null   # resolving by accepting the deletion
out=$("$MYGIT" status 2>&1); check "rm resolves the conflict" "All conflicts fixed" "$out"
"$MYGIT" commit -m "accept deletion" >/dev/null 2>&1; rc=$?; expect_ok "commit after rm resolution" "$rc"
check_missing "file gone after delete resolution" "md.txt"
"$MYGIT" branch -d deleter >/dev/null

echo gone > gone.txt
"$MYGIT" add gone.txt >/dev/null
"$MYGIT" commit -m "gone arrives" >/dev/null
"$MYGIT" checkout -b cleaner >/dev/null
"$MYGIT" rm gone.txt >/dev/null
"$MYGIT" commit -m "cleaner removes gone" >/dev/null
"$MYGIT" checkout master >/dev/null
echo other > other.txt
"$MYGIT" add other.txt >/dev/null
"$MYGIT" commit -m "master adds other" >/dev/null
"$MYGIT" merge cleaner >/dev/null 2>&1; rc=$?; expect_ok "one-sided deletion merges clean" "$rc"
check_missing "clean deletion applied by merge" "gone.txt"
"$MYGIT" branch -d cleaner >/dev/null

# ---- add/add over an empty base -----------------------------------------
"$MYGIT" checkout -b adder >/dev/null
echo "adder version" > new.txt
"$MYGIT" add new.txt >/dev/null
"$MYGIT" commit -m "adder adds new" >/dev/null
"$MYGIT" checkout master >/dev/null
echo "master version" > new.txt
"$MYGIT" add new.txt >/dev/null
"$MYGIT" commit -m "master adds new" >/dev/null
"$MYGIT" merge adder >/dev/null 2>&1; rc=$?; expect_fail "add/add exits nonzero" "$rc"
out=$(cat new.txt)
check "add/add ours content" "master version" "$out"
check "add/add theirs content" "adder version" "$out"
echo "merged choice" > new.txt
"$MYGIT" add new.txt >/dev/null
"$MYGIT" commit -m "pick new.txt" >/dev/null 2>&1; rc=$?; expect_ok "add/add resolved by add" "$rc"
"$MYGIT" branch -d adder >/dev/null

# identical adds on both sides resolve without a conflict
"$MYGIT" checkout -b twin-a >/dev/null
echo twin > twin.txt
"$MYGIT" add twin.txt >/dev/null
"$MYGIT" commit -m "twin on a" >/dev/null
"$MYGIT" checkout master >/dev/null
echo twin > twin.txt
"$MYGIT" add twin.txt >/dev/null
"$MYGIT" commit -m "twin on master" >/dev/null
"$MYGIT" merge twin-a >/dev/null 2>&1; rc=$?; expect_ok "identical adds merge clean" "$rc"
out=$(cat twin.txt); check "identical add keeps the content" "twin" "$out"
"$MYGIT" branch -d twin-a >/dev/null

# ---- unrelated histories are refused ------------------------------------
alien_id=$(printf 'alien-root' | sha256_stdin)
alien_obj=$(printf 'alien content\n' | sha256_stdin)
printf 'alien content\n' > ".mygit/objects/$alien_obj"
printf '\n2026-01-01T00:00:00.000000\nalien history\n--FILES--\nalien.txt %s\n' "$alien_obj" > ".mygit/commits/$alien_id"
printf '%s' "$alien_id" > .mygit/refs/heads/alien
out=$("$MYGIT" merge alien 2>&1); check "unrelated histories refused" "unrelated histories" "$out"
"$MYGIT" merge alien >/dev/null 2>&1; rc=$?; expect_fail "unrelated merge exits nonzero" "$rc"
"$MYGIT" branch -D alien >/dev/null

# ---- the dirty-tree guard covers merges too -----------------------------
"$MYGIT" branch ahead >/dev/null
"$MYGIT" checkout ahead >/dev/null
echo "ahead advances" > guard.txt
"$MYGIT" add guard.txt >/dev/null
"$MYGIT" commit -m "ahead advances" >/dev/null
"$MYGIT" checkout master >/dev/null
echo "unsaved" >> notes.txt
out=$("$MYGIT" merge ahead 2>&1); check "dirty tree blocks ff merge" "cannot merge" "$out"
"$MYGIT" merge ahead >/dev/null 2>&1; rc=$?; expect_fail "dirty merge exits nonzero" "$rc"
"$MYGIT" restore notes.txt >/dev/null
"$MYGIT" merge ahead >/dev/null 2>&1; rc=$?; expect_ok "clean tree ff merges" "$rc"
check_file "ff merge brought the file" "guard.txt"
"$MYGIT" branch -d ahead >/dev/null

# ---- the base finder walks through earlier merge commits ----------------
"$MYGIT" checkout -b lane >/dev/null
echo lane > lane.txt
"$MYGIT" add lane.txt >/dev/null
"$MYGIT" commit -m "lane work" >/dev/null
"$MYGIT" checkout master >/dev/null
echo dock > dock.txt
"$MYGIT" add dock.txt >/dev/null
"$MYGIT" commit -m "dock work" >/dev/null
"$MYGIT" merge lane >/dev/null 2>&1; rc=$?; expect_ok "second three-way merge over a merge commit" "$rc"
check_file "second merge brought lane.txt" "lane.txt"
"$MYGIT" branch -d lane >/dev/null

# ---- tags -------------------------------------------------------------
out=$("$MYGIT" tag v0.9 2>&1); check "tag created" "Created tag 'v0.9'" "$out"
out=$("$MYGIT" tag v0.9 2>&1); check "duplicate tag rejected" "already exists" "$out"
out=$("$MYGIT" tag 2>&1); check "tag listing shows the tag" "v0.9" "$out"
"$MYGIT" checkout v0.9 >/dev/null
out=$("$MYGIT" status 2>&1); check "checkout by tag detaches" "HEAD detached at" "$out"
out=$("$MYGIT" show v0.9 2>&1); check "show resolves tags" "tag v0.9" "$out"
"$MYGIT" checkout master >/dev/null

# ---- .mygitignore and untracked --------------------------------------
printf '*.log\n# build output\ntmp/\n' > .mygitignore
echo "junk" > run.log
mkdir -p tmp/cache
echo "deep" > tmp/cache/deep.bin
echo "visible" > untracked.txt
out=$("$MYGIT" add run.log 2>&1); check "ignored file skipped on add" "matched by .mygitignore" "$out"
out=$("$MYGIT" status 2>&1)
check "untracked section present" "Untracked files:" "$out"
check "untracked file listed" "untracked.txt" "$out"
out=$(grep -c "run.log" <<<"$out"); check "ignored file not listed" "0" "$out"
out=$("$MYGIT" add untracked.txt 2>&1); check "untracked file can be staged" "Staged file: untracked.txt" "$out"

# ---- checkout -b -------------------------------------------------------
# commit the pending staging so the tree state below is predictable
"$MYGIT" commit -m "ignore rules and untracked" >/dev/null

out=$("$MYGIT" checkout -b 2>&1); check "checkout -b without a name fails" "requires a branch name" "$out"
"$MYGIT" checkout -b >/dev/null 2>&1; rc=$?; expect_fail "checkout -b without a name exits nonzero" "$rc"

out=$("$MYGIT" checkout -b feat 2>&1); check "checkout -b creates and switches" "Switched to a new branch 'feat'" "$out"
"$MYGIT" checkout -b feat >/dev/null 2>&1; rc=$?; expect_fail "duplicate checkout -b exits nonzero" "$rc"
out=$("$MYGIT" status 2>&1); check "status follows the new branch" "On branch feat" "$out"

# unstaged edits ride along instead of blocking, the same trade git makes
printf 'carry me\n' >> notes.txt
out=$("$MYGIT" checkout -b carry 2>&1); check "checkout -b carries unstaged edits" "Switched to a new branch 'carry'" "$out"
out=$(cat notes.txt); check "edits survived the switch" "carry me" "$out"
"$MYGIT" restore notes.txt >/dev/null
"$MYGIT" checkout master >/dev/null
"$MYGIT" branch -d carry >/dev/null

# ---- tag -d ------------------------------------------------------------
out=$("$MYGIT" tag -d 2>&1); check "tag -d without a name fails" "requires a tag name" "$out"
out=$("$MYGIT" tag -d nosuchtag 2>&1); check "deleting a missing tag fails" "not found" "$out"
"$MYGIT" tag tmp-tag >/dev/null
out=$("$MYGIT" tag -d tmp-tag 2>&1); check "tag deleted" "Deleted tag 'tmp-tag'" "$out"
out=$("$MYGIT" tag 2>&1 | grep -c "tmp-tag"); check "deleted tag leaves the list" "0" "$out"

# ---- cat-file ----------------------------------------------------------
# format 2 index: the hash is the first field, the path the second
obj=$(awk '$2=="hello.txt"{print $1}' .mygit/index)
out=$("$MYGIT" cat-file "$obj" 2>&1); check "cat-file dumps an object" "hello mygit" "$out"
out=$("$MYGIT" cat-file "${obj:0:10}" 2>&1); check "cat-file resolves a prefix" "hello mygit" "$out"
top=$("$MYGIT" log --oneline | head -1 | awk '{print $2}')
out=$("$MYGIT" cat-file "$top" 2>&1); check "cat-file dumps a commit record" "--FILES--" "$out"
out=$("$MYGIT" cat-file "$top" 2>&1); check "commit record carries the message" "ignore rules and untracked" "$out"
out=$("$MYGIT" cat-file deadbeefdeadbeef 2>&1); check "cat-file of a missing hash" "not found" "$out"
"$MYGIT" cat-file deadbeefdeadbeef >/dev/null 2>&1; rc=$?; expect_fail "cat-file of a missing hash exits nonzero" "$rc"

# ---- stash: park, list, pop, apply, drop --------------------------------
# a clean tree has nothing to park
out=$("$MYGIT" stash 2>&1); check "clean stash says so" "No local changes to save" "$out"
"$MYGIT" stash >/dev/null 2>&1; rc=$?; expect_ok "clean stash exits zero" "$rc"

printf 'parked edit\n' >> notes.txt
out=$("$MYGIT" stash 2>&1); check "stash announces the save" "Saved working directory and index state WIP on master:" "$out"
out=$(cat notes.txt); check "stash reset the file" "v2 line" "$out"
out=$("$MYGIT" status 2>&1)
check "stash clears staged changes" "0" "$(grep -c 'Changes to be committed:' <<<"$out")"
check "stash clears unstaged changes" "0" "$(grep -c 'Changes not staged for commit:' <<<"$out")"
out=$("$MYGIT" stash list 2>&1); check "stash lists the entry" "stash@{0}: WIP on master" "$out"
out=$("$MYGIT" log --oneline 2>&1 | grep -c "WIP on"); check "stash commit stays out of log" "0" "$out"

# a staged new file parks with everything else and leaves the disk
echo "brand new" > parked.txt
"$MYGIT" add parked.txt >/dev/null
"$MYGIT" stash >/dev/null
check_missing "staged new file leaves the disk" "parked.txt"
out=$("$MYGIT" stash list 2>&1 | grep -c "stash@{"); check "stash stack grows" "2" "$out"

# pop restores the newest unstaged and drops it
out=$("$MYGIT" stash pop 2>&1); check "pop announces the drop" "Dropped stash@{0}" "$out"
out=$(cat parked.txt); check "pop restored the parked file" "brand new" "$out"
out=$("$MYGIT" stash list 2>&1 | grep -c "stash@{"); check "pop shrank the stack" "1" "$out"
rm parked.txt

# the edit parked first comes back the same way
out=$("$MYGIT" stash pop 2>&1); check "next pop brings the edit" "Dropped stash@{0}" "$out"
out=$(cat notes.txt); check "parked edit came back" "parked edit" "$out"
"$MYGIT" restore notes.txt >/dev/null
out=$("$MYGIT" stash pop 2>&1); check "pop on an empty stack refused" "No stash entries found" "$out"
"$MYGIT" stash pop >/dev/null 2>&1; rc=$?; expect_fail "empty pop exits nonzero" "$rc"

# apply restores without dropping; drop removes by hand
printf 'apply me\n' >> notes.txt
"$MYGIT" stash >/dev/null
out=$("$MYGIT" stash apply 2>&1); check "apply restores without dropping" "Applied stash@{0}" "$out"
out=$("$MYGIT" stash list 2>&1 | grep -c "stash@{"); check "apply keeps the entry" "1" "$out"
out=$("$MYGIT" stash drop 2>&1); check "drop removes the entry" "Dropped stash@{0}" "$out"
"$MYGIT" restore notes.txt >/dev/null
out=$("$MYGIT" stash drop 2>&1); check "drop on an empty stack refused" "No stash entries found" "$out"

# pop onto a tree that moved since the stash: the three-way engine merges
printf 'aaa\nbbb\nccc\nddd\neee\nfff\nggg\nhhh\niii\njjj\n' > multi.txt
"$MYGIT" add multi.txt >/dev/null
"$MYGIT" commit -m "multi base" >/dev/null
printf 'AAA-stashed\nbbb\nccc\nddd\neee\nfff\nggg\nhhh\niii\njjj\n' > multi.txt
"$MYGIT" stash >/dev/null
printf 'aaa\nbbb\nccc\nddd\neee\nfff\nggg\nhhh\niii\nJJJ-dirty\n' > multi.txt
out=$("$MYGIT" stash pop 2>&1); check "diverged pop auto-merges" "Auto-merging multi.txt" "$out"
out=$(head -1 multi.txt); check "stashed top edit applied" "AAA-stashed" "$out"
out=$(tail -1 multi.txt); check "local bottom edit survived" "JJJ-dirty" "$out"
"$MYGIT" add multi.txt >/dev/null
"$MYGIT" commit -m "both edits" >/dev/null

# touching the same lines conflicts, keeps the entry, exits nonzero
# (full rewrites, not sed -i: BSD sed rejects GNU-style in-place edits)
printf 'AAA-stashed\nbbb\nCCC-stash-side\nddd\neee\nfff\nggg\nhhh\niii\nJJJ-dirty\n' > multi.txt
"$MYGIT" stash >/dev/null
printf 'AAA-stashed\nbbb\nCCC-dirty-side\nddd\neee\nfff\nggg\nhhh\niii\nJJJ-dirty\n' > multi.txt
"$MYGIT" stash pop >/dev/null 2>&1; rc=$?; expect_fail "conflicting pop exits nonzero" "$rc"
out=$(grep -c "<<<<<<< Updated upstream" multi.txt); check "pop writes conflict markers" "1" "$out"
out=$("$MYGIT" stash list 2>&1 | grep -c "stash@{"); check "conflicted pop keeps the entry" "1" "$out"
"$MYGIT" restore multi.txt >/dev/null
out=$("$MYGIT" stash drop 2>&1); check "conflict cleanup drop" "Dropped stash@{0}" "$out"

# an untracked impostor blocks the pop instead of being overwritten
echo "wanted content" > would-overwrite.txt
"$MYGIT" add would-overwrite.txt >/dev/null
"$MYGIT" stash >/dev/null
check_missing "guard setup parks the file" "would-overwrite.txt"
echo "impostor content" > would-overwrite.txt
out=$("$MYGIT" stash pop 2>&1); check "untracked impostor blocks the pop" "would be overwritten" "$out"
"$MYGIT" stash pop >/dev/null 2>&1; rc=$?; expect_fail "blocked pop exits nonzero" "$rc"
out=$(cat would-overwrite.txt); check "blocked pop left the impostor" "impostor content" "$out"
out=$("$MYGIT" stash list 2>&1 | grep -c "stash@{"); check "blocked pop keeps the entry" "1" "$out"
rm would-overwrite.txt
out=$("$MYGIT" stash pop 2>&1); check "pop succeeds once the way is clear" "Dropped stash@{0}" "$out"
rm would-overwrite.txt # popped back as an untracked file

# the state-machine guard: nothing parks or pops mid-merge
touch .mygit/MERGE_HEAD
printf 'guard edit\n' >> notes.txt
out=$("$MYGIT" stash 2>&1); check "save refused mid-merge" "merge is in progress" "$out"
out=$("$MYGIT" stash pop 2>&1); check "pop refused mid-merge" "merge is in progress" "$out"
rm .mygit/MERGE_HEAD
"$MYGIT" restore notes.txt >/dev/null
out=$("$MYGIT" stash list 2>&1 | grep -c "stash@{"); check "stack empty at the end" "0" "$out"

# ---- hooks ---------------------------------------------------------------
# .mygit/hooks scripts gate commits, like git's: pre-commit may veto the
# commit, post-commit is fire-and-forget. Only explicit commits pass the
# gate; the auto-commit a clean merge creates stays hook-free.

# a vetoing pre-commit stops the commit without writing any state
echo "hooked content" > hooked.txt
"$MYGIT" add hooked.txt >/dev/null
printf '#!/bin/sh\necho "pre-commit: lint failed"\nexit 1\n' > .mygit/hooks/pre-commit
chmod +x .mygit/hooks/pre-commit
out=$("$MYGIT" commit -m "vetoed" 2>&1); rc=$?
expect_fail "pre-commit veto exits nonzero" "$rc"
check "vetoing hook output reaches the user" "pre-commit: lint failed" "$out"
out=$("$MYGIT" log --oneline 2>&1 | grep -c "vetoed"); check "vetoed commit never lands" "0" "$out"

# a passing pre-commit lets the commit through, output and all
printf '#!/bin/sh\necho "pre-commit: lint ok"\n' > .mygit/hooks/pre-commit
out=$("$MYGIT" commit -m "hooked" 2>&1); rc=$?
expect_ok "passing pre-commit commits" "$rc"
check "passing hook output visible" "pre-commit: lint ok" "$out"
out=$("$MYGIT" log --oneline 2>&1); check "hooked commit in history" "hooked" "$out"

# post-commit fires after a success; its exit code is ignored
printf '#!/bin/sh\necho "post: ok" >> postlog; exit 3\n' > .mygit/hooks/post-commit
chmod +x .mygit/hooks/post-commit
echo "more content" >> hooked.txt
"$MYGIT" add hooked.txt >/dev/null
"$MYGIT" commit -m "with post" >/dev/null; rc=$?
expect_ok "failing post-commit does not fail the commit" "$rc"
check_file "post-commit ran" "postlog"
out=$(cat postlog); check "post-commit side effect" "post: ok" "$out"
rm -f .mygit/hooks/post-commit

# an existing but non-executable pre-commit refuses the commit, like git's
# "cannot run" error (POSIX only: sh on Windows ignores the emulated bit)
if [[ "$windows" -eq 0 ]]; then
    printf 'not executable\n' > .mygit/hooks/pre-commit
    chmod 644 .mygit/hooks/pre-commit
    echo "even more" >> hooked.txt
    "$MYGIT" add hooked.txt >/dev/null
    out=$("$MYGIT" commit -m "blocked" 2>&1); rc=$?
    expect_fail "non-executable pre-commit refuses" "$rc"
    check "refusal explains itself" "cannot run" "$out"
fi

# the merge auto-commit does not run hooks; explicit commits do
printf '#!/bin/sh\necho fired >> firings\n' > .mygit/hooks/pre-commit
chmod +x .mygit/hooks/pre-commit
# own file, not an edit of hooked.txt: on Windows the exec-bit block above
# is skipped, so the tree may already be clean here
echo "pending content" > pending.txt
"$MYGIT" add pending.txt >/dev/null
"$MYGIT" commit -m "pending edit" >/dev/null
check_file "explicit commits run the hook" "firings"
"$MYGIT" checkout -b hooks-dev >/dev/null
echo "branch work" > branchfile.txt
"$MYGIT" add branchfile.txt >/dev/null
rm -f firings
"$MYGIT" commit -m "branch work" >/dev/null
check_file "branch commit ran the hook too" "firings"
"$MYGIT" checkout master >/dev/null
echo "master work" > masterfile.txt
"$MYGIT" add masterfile.txt >/dev/null
"$MYGIT" commit -m "master work" >/dev/null
rm -f firings
"$MYGIT" merge hooks-dev >/dev/null; rc=$?
expect_ok "clean merge succeeds" "$rc"
check_missing "merge auto-commit skips the hook" "firings"

# concluding a conflicted merge through 'mygit commit' passes the gate,
# and a veto there leaves the merge state intact for a retry
printf 'hooks base\n' > both.txt
"$MYGIT" add both.txt >/dev/null
"$MYGIT" commit -m "both base" >/dev/null
"$MYGIT" checkout -b hooks-side >/dev/null
printf 'side line\n' > both.txt
"$MYGIT" add both.txt >/dev/null
"$MYGIT" commit -m "side edit" >/dev/null
"$MYGIT" checkout master >/dev/null
printf 'master line\n' > both.txt
"$MYGIT" add both.txt >/dev/null
"$MYGIT" commit -m "master edit" >/dev/null
"$MYGIT" merge hooks-side >/dev/null 2>&1
printf '#!/bin/sh\necho veto again; exit 1\n' > .mygit/hooks/pre-commit
chmod +x .mygit/hooks/pre-commit
printf 'resolved line\n' > both.txt
"$MYGIT" add both.txt >/dev/null
out=$("$MYGIT" commit -m "conclude" 2>&1); rc=$?
expect_fail "pre-commit vetoes the merge-concluding commit too" "$rc"
check_file "veto keeps the merge state" ".mygit/MERGE_HEAD"
rm -f .mygit/hooks/pre-commit
"$MYGIT" commit -m "conclude" >/dev/null; rc=$?
expect_ok "retry commits once the hook is gone" "$rc"
out=$("$MYGIT" show HEAD 2>&1 | grep -c "^parent"); check "merge conclusion has two parents" "2" "$out"
rm -f .mygit/hooks/pre-commit .mygit/hooks/post-commit

# ---- clone ----------------------------------------------------------------
# a local copy of an existing repository: the store travels verbatim, the
# working tree of HEAD is materialized, runtime state stays behind

# source with branches, a tag and a merge commit in its history
printf 'clone base\n' > cb.txt
"$MYGIT" add cb.txt >/dev/null
"$MYGIT" commit -m "clone base" >/dev/null
"$MYGIT" checkout -b clone-feat >/dev/null
echo "feat file" > cf.txt
"$MYGIT" add cf.txt >/dev/null
"$MYGIT" commit -m "feat file" >/dev/null
"$MYGIT" checkout master >/dev/null
echo "master file" > mf.txt
"$MYGIT" add mf.txt >/dev/null
"$MYGIT" commit -m "master file" >/dev/null
"$MYGIT" merge clone-feat >/dev/null
"$MYGIT" tag clone-v1 >/dev/null
src_master_tip=$(cat .mygit/refs/heads/master)
src_feat_tip=$(cat .mygit/refs/heads/clone-feat)

# relative paths everywhere: an MSYS-style absolute path would not reach
# the native windows binary, and the suite stays portable this way
out=$("$MYGIT" clone . cloned 2>&1); rc=$?
expect_ok "clone succeeds" "$rc"
check "clone announces itself" "Cloning into 'cloned'" "$out"
check "clone finishes" "done." "$out"

cd "$WORK/cloned"
out=$("$MYGIT" status 2>&1)
check "clone status is clean" "nothing to commit, working tree clean" "$out"
out=$("$MYGIT" log --oneline 2>&1)
check "clone has the base commit" "clone base" "$out"
check "clone has the merge commit" "Merge branch 'clone-feat'" "$out"
out=$(cat .mygit/refs/heads/master); check "master tip identical" "$src_master_tip" "$out"
out=$(cat .mygit/refs/heads/clone-feat); check "feature tip identical" "$src_feat_tip" "$out"
out=$("$MYGIT" tag 2>&1); check "tag carried across" "clone-v1" "$out"
out=$(cat cb.txt); check "base file materialized" "clone base" "$out"
check_file "branch file materialized" "cf.txt"
check_file "master file materialized" "mf.txt"
check_missing "hooks do not travel" ".mygit/hooks/pre-commit"
out=$("$MYGIT" stash list 2>&1 | grep -c "stash@{"); check "clone stash stack empty" "0" "$out"

# the clone is immediately usable for new work
echo "post-clone edit" >> cb.txt
"$MYGIT" add cb.txt >/dev/null
out=$("$MYGIT" commit -m "work in the clone" 2>&1)
check "committing inside the clone works" "work in the clone" "$out"
cd "$WORK"

# errors: missing source, occupied destination, name collision
out=$("$MYGIT" clone nowhere dst-x 2>&1); rc=$?
expect_fail "clone of a missing source fails" "$rc"
check "missing source explains itself" "does not exist" "$out"
out=$("$MYGIT" clone cloned cloned 2>&1); rc=$?
expect_fail "clone into a non-empty destination fails" "$rc"
check "occupied destination explains itself" "not an empty directory" "$out"

# an existing empty directory is a legal destination
mkdir empty-dst
out=$("$MYGIT" clone cloned empty-dst 2>&1); rc=$?
expect_ok "clone into an empty existing dir succeeds" "$rc"
check_file "empty-dir clone has the tree" "empty-dst/cb.txt"

# default destination is the source's basename: the source lives one level
# down so the inferred name is fresh here (cloning 'cloned' itself would
# collide, like git refuses when 'cloned/' already exists)
rm -rf nested default-src
mkdir -p nested/default-src
(
    cd nested/default-src || exit 1
    "$MYGIT" init >/dev/null
    echo "default" > d.txt
    "$MYGIT" add d.txt >/dev/null
    "$MYGIT" commit -m "d" >/dev/null
)
out=$("$MYGIT" clone nested/default-src 2>&1)
check "default dst is the basename" "Cloning into 'default-src'" "$out"
check_file "default clone materialized" "default-src/d.txt"

# runtime state stays behind: a mid-merge source clones clean
cd "$WORK/cloned"
printf 'conflict base\n' > both.txt
"$MYGIT" add both.txt >/dev/null
"$MYGIT" commit -m "both base" >/dev/null
"$MYGIT" checkout -b clone-side >/dev/null
printf 'side line\n' > both.txt
"$MYGIT" add both.txt >/dev/null
"$MYGIT" commit -m "side edit" >/dev/null
"$MYGIT" checkout master >/dev/null
printf 'master line\n' > both.txt
"$MYGIT" add both.txt >/dev/null
"$MYGIT" commit -m "master edit" >/dev/null
echo "parked edit" >> cf.txt
"$MYGIT" stash >/dev/null # parked BEFORE the merge: mid-merge stashing refuses
"$MYGIT" merge clone-side >/dev/null 2>&1
"$MYGIT" clone ../cloned ../midmerge-clone >/dev/null
cd "$WORK/midmerge-clone"
out=$("$MYGIT" status 2>&1)
check "mid-merge clone starts clean" "nothing to commit, working tree clean" "$out"
check_missing "merge state does not travel" ".mygit/MERGE_HEAD"
check_missing "stash does not travel" ".mygit/stash"
cd "$WORK/cloned"
"$MYGIT" merge --abort >/dev/null 2>&1
"$MYGIT" stash pop >/dev/null 2>&1
"$MYGIT" restore cf.txt >/dev/null 2>&1
out=$("$MYGIT" status 2>&1); check "source back to normal after the experiment" "nothing to commit, working tree clean" "$out"
cd "$WORK"

# ---- staging directories and unstaging ----------------------------------
# a private repo with real subdirectories: 'add' walks directories and
# 'restore --staged' unwinds the index without touching the tree
rm -rf stage-lab
mkdir stage-lab
cd stage-lab || exit 1
"$MYGIT" init >/dev/null
mkdir -p src/util assets docs
printf 'int core() { return 0; }\n' > src/core.cpp
printf 'int util() { return 1; }\n' > src/util/util.cpp
printf '# guide\n' > docs/guide.md
printf 'logo\n' > assets/logo.txt
mkdir build
printf 'junk\n' > build/out.bin
printf 'build/\n*.log\n' > .mygitignore

out=$("$MYGIT" add . 2>&1)
check "dir add stages nested files" "Staged file: src/util/util.cpp" "$out"
check "dir add stages sibling directories" "Staged file: docs/guide.md" "$out"
check "dir add stages dotfiles too" "Staged file: .mygitignore" "$out"
check "dir add stays quiet about ignored files" "0" "$(grep -c Skipping <<<"$out")"
check_missing "ignored file never reached the store" ".mygit/objects/$(printf 'junk\n' | sha256_stdin)"

out=$("$MYGIT" commit -m "scaffold" 2>&1); check "dir add commit counts files" "5 files" "$out"
out=$("$MYGIT" show HEAD 2>&1)
check "nested path is in the commit record" "src/util/util.cpp" "$out"
out=$("$MYGIT" status 2>&1); check "tree clean after dir add commit" "working tree clean" "$out"

out=$("$MYGIT" add . 2>&1); check "re-adding a committed tree succeeds" "Staged file: src/core.cpp" "$out"
out=$("$MYGIT" status 2>&1); check "re-add changes nothing" "working tree clean" "$out"

out=$("$MYGIT" add assets/ 2>&1); check "trailing slash still stages" "Staged file: assets/logo.txt" "$out"
out=$("$MYGIT" add src 2>&1); check "bare directory name stages" "Staged file: src/util/util.cpp" "$out"

# materialization across commits depends on write_file creating parents
"$MYGIT" branch gone >/dev/null          # gone sits at the pre-deep tip
mkdir -p deep/nested
printf 'deep file\n' > deep/nested/file.txt
"$MYGIT" add deep >/dev/null
"$MYGIT" commit -m "deep file" >/dev/null
"$MYGIT" checkout gone >/dev/null 2>&1
check_missing "leaving removes the nested file" "deep/nested/file.txt"
"$MYGIT" checkout master >/dev/null
check_file "coming back recreates it" "deep/nested/file.txt"
out=$(cat deep/nested/file.txt); check "recreated nested file has content" "deep file" "$out"

# clone must materialize nested paths too
rm -rf stage-clone
"$MYGIT" clone . stage-clone >/dev/null 2>&1
check_file "clone materializes nested paths" "stage-clone/src/util/util.cpp"
out=$(cat stage-clone/src/util/util.cpp); check "cloned nested file intact" "int util()" "$out"
rm -rf stage-clone

# ---- restore --staged: unwind the index, never the tree ----
printf 'brand new\n' > fresh.txt
"$MYGIT" add fresh.txt >/dev/null
out=$("$MYGIT" status 2>&1); check "staged new file is in the index" "new file:   fresh.txt" "$out"
out=$("$MYGIT" restore --staged fresh.txt 2>&1)
check "unstage announces itself" "Unstaged 'fresh.txt'" "$out"
check_file "unstage keeps the file on disk" "fresh.txt"
out=$("$MYGIT" restore --staged fresh.txt 2>&1)
check "re-unstaging a removed entry refused" "did not match any staged file" "$out"
"$MYGIT" restore --staged fresh.txt >/dev/null 2>&1; rc=$?; expect_fail "re-unstage exits nonzero" "$rc"
out=$("$MYGIT" status 2>&1)
check "unstaged new file is untracked again" "Untracked files:" "$out"
check "no staged section left for it" "0" "$(grep -c 'new file:' <<<"$out")"

printf 'int core() { return 7; }\n' > src/core.cpp
"$MYGIT" add src/core.cpp >/dev/null
out=$("$MYGIT" diff --staged 2>&1); check "staged edit visible first" "+int core() { return 7; }" "$out"
out=$("$MYGIT" restore --staged src/core.cpp 2>&1)
check "unstage of an edit announces itself" "Unstaged 'src/core.cpp'" "$out"
out=$("$MYGIT" diff --staged 2>&1); check_empty "index is back at HEAD" "$out"
out=$(cat src/core.cpp); check "working tree kept the edit" "return 7" "$out"
out=$("$MYGIT" status 2>&1); check "the edit shows as unstaged" "Changes not staged for commit:" "$out"

# a tracked file's unstage is idempotent: the entry sits at HEAD already
"$MYGIT" restore --staged src/core.cpp >/dev/null 2>&1
out=$("$MYGIT" status 2>&1); check "idempotent unstage still clean" "nothing added to commit" "$out"
out=$("$MYGIT" restore --staged never-staged.txt 2>&1)
check "unstage of an unknown file refused" "did not match any staged file" "$out"
"$MYGIT" restore --staged never-staged.txt >/dev/null 2>&1; rc=$?; expect_fail "unknown unstage exits nonzero" "$rc"

# ---- unstage vs a conflicted merge ----
# the unstage battery deliberately left src/core.cpp edited and fresh.txt
# untracked: put the tree back so checkout and commit can move again
"$MYGIT" restore src/core.cpp >/dev/null
rm fresh.txt
printf '1\n2\n3\n' > conf.txt
"$MYGIT" add conf.txt >/dev/null
"$MYGIT" commit -m "conf base" >/dev/null
"$MYGIT" checkout -b rival >/dev/null
printf '1\nRIVAL\n3\n' > conf.txt
"$MYGIT" add conf.txt >/dev/null
"$MYGIT" commit -m "rival edit" >/dev/null
"$MYGIT" checkout master >/dev/null
printf '1\nMASTER\n3\n' > conf.txt
"$MYGIT" add conf.txt >/dev/null
"$MYGIT" commit -m "master edit" >/dev/null
"$MYGIT" merge rival >/dev/null 2>&1
out=$("$MYGIT" restore --staged conf.txt 2>&1)
check "unstage refuses an unresolved conflict" "unresolved merge conflict" "$out"
"$MYGIT" restore --staged conf.txt >/dev/null 2>&1; rc=$?; expect_fail "conflicted unstage exits nonzero" "$rc"
"$MYGIT" merge --abort >/dev/null 2>&1
out=$("$MYGIT" status 2>&1); check "abort after refused unstage is clean" "working tree clean" "$out"
"$MYGIT" branch -d rival >/dev/null

# ---- refusing to stage nothing ----
mkdir void
out=$("$MYGIT" add void 2>&1)
check "empty directory refused" "holds nothing to stage" "$out"
"$MYGIT" add void >/dev/null 2>&1; rc=$?; expect_fail "empty directory exits nonzero" "$rc"
mkdir allignored
printf 'noise\n' > allignored/trace.log
out=$("$MYGIT" add allignored 2>&1)
check "fully ignored directory refused" "holds nothing to stage" "$out"
"$MYGIT" add allignored >/dev/null 2>&1; rc=$?; expect_fail "fully ignored directory exits nonzero" "$rc"
out=$("$MYGIT" add missing-dir 2>&1); check "missing path reports not found" "not found" "$out"
"$MYGIT" add >/dev/null 2>&1; rc=$?; expect_fail "bare add exits nonzero" "$rc"
out=$("$MYGIT" add 2>&1); check "bare add explains itself" "'mygit add .' stages everything" "$out"

# '-A' is an alias for '.'
printf 'alias staged\n' > viaflag.txt
out=$("$MYGIT" add -A 2>&1); check "add -A stages everything" "Staged file: viaflag.txt" "$out"
"$MYGIT" restore --staged viaflag.txt >/dev/null
printf 'alias staged\n' > viaflag.txt
out=$("$MYGIT" add --all 2>&1); check "add --all alias too" "Staged file: viaflag.txt" "$out"

# a nested repository's store must never leak into the parent index; it
# runs last because the sub/.mygit files stay untracked by design
mkdir -p sub
(
    cd sub || exit 1
    "$MYGIT" init >/dev/null
    echo "inner" > y.txt
    "$MYGIT" add y.txt >/dev/null
    "$MYGIT" commit -m "inner" >/dev/null
)
out=$("$MYGIT" add . 2>&1)
check "nested repo file is stageable" "Staged file: sub/y.txt" "$out"
check "nested store never gets staged" "0" "$(grep -c 'Staged file: sub/\.mygit' <<<"$out")"
"$MYGIT" commit -m "with sub" >/dev/null
out=$("$MYGIT" status 2>&1)
check "nested store shows as untracked, not staged" "nothing added to commit" "$out"

# bare restore explains itself instead of falling to usage
"$MYGIT" restore >/dev/null 2>&1; rc=$?; expect_fail "bare restore exits nonzero" "$rc"
out=$("$MYGIT" restore 2>&1); check "bare restore explains itself" "requires a file" "$out"
"$MYGIT" restore --staged >/dev/null 2>&1; rc=$?; expect_fail "flag without a file exits nonzero" "$rc"

cd "$WORK"

# ---- blame: who last touched each line ----------------------------------
mkdir blame-out
out=$(cd blame-out && "$MYGIT" blame f.txt 2>&1)
check "blame outside a repo" "not a MyGit repository" "$out"
mkdir blame-fresh
out=$(cd blame-fresh && "$MYGIT" init >/dev/null && "$MYGIT" blame f.txt 2>&1)
check "blame before any commit" "no commits yet" "$out"

printf 'alpha\nbeta\ngamma\n' > story.txt
"$MYGIT" add story.txt >/dev/null
out=$("$MYGIT" commit -m "story first draft" 2>&1)
c1=$(sed -n 's/^\[[^] ]* \([0-9a-f]\{7\}\)\].*/\1/p' <<<"$out")
printf 'alpha\nBETA\ngamma\n' > story.txt
"$MYGIT" add story.txt >/dev/null
out=$("$MYGIT" commit -m "rewrite the middle" 2>&1)
c2=$(sed -n 's/^\[[^] ]* \([0-9a-f]\{7\}\)\].*/\1/p' <<<"$out")

out=$("$MYGIT" blame story.txt 2>&1)
check "untouched lines keep their author" "$c1" "$(sed -n '1p' <<<"$out")"
check "edited line names its editor" "$c2" "$(sed -n '2p' <<<"$out")"
check "content survives blame" "BETA" "$out"
check "lines are numbered" "2) BETA" "$out"

# a ten-line file exercises the right-aligned number column
printf 'l1\nl2\nl3\nl4\nl5\nl6\nl7\nl8\nl9\nl10\n' > wide.txt
"$MYGIT" add wide.txt >/dev/null
"$MYGIT" commit -m "ten lines" >/dev/null
out=$("$MYGIT" blame wide.txt 2>&1)
check "number column widens for double digits" "10) l10" "$out"

# blame at an older commit: history as it stood there
out=$("$MYGIT" blame story.txt "$c1" 2>&1)
check "older commit shows old authorship" "$c1" "$(sed -n '2p' <<<"$out")"
check "older commit shows old content" "beta" "$out"
"$MYGIT" tag vstory "$c1" >/dev/null
out=$("$MYGIT" blame story.txt vstory 2>&1)
check "blame resolves a tag" "beta" "$out"

# a file born later blames only its creator
echo "born late" > late.txt
"$MYGIT" add late.txt >/dev/null
out=$("$MYGIT" commit -m "late file" 2>&1)
c3=$(sed -n 's/^\[[^] ]* \([0-9a-f]\{7\}\)\].*/\1/p' <<<"$out")
out=$("$MYGIT" blame late.txt 2>&1)
check "late file blames its creator" "$c3" "$(sed -n '1p' <<<"$out")"

# merge attribution: each side's edit credits the branch commit that
# wrote it, untouched lines stay with the base, and the merge commit
# itself owns nothing
printf 'm1\nm2\nm3\nm4\n' > mb.txt
"$MYGIT" add mb.txt >/dev/null
out=$("$MYGIT" commit -m "blame merge base" 2>&1)
b0=$(sed -n 's/^\[[^] ]* \([0-9a-f]\{7\}\)\].*/\1/p' <<<"$out")
"$MYGIT" checkout -b feat-b >/dev/null
printf 'm1\nFEATURE\nm3\nm4\n' > mb.txt
"$MYGIT" add mb.txt >/dev/null
out=$("$MYGIT" commit -m "feature line" 2>&1)
cf=$(sed -n 's/^\[[^] ]* \([0-9a-f]\{7\}\)\].*/\1/p' <<<"$out")
"$MYGIT" checkout master >/dev/null
printf 'm1\nm2\nm3\nMASTERLINE\n' > mb.txt
"$MYGIT" add mb.txt >/dev/null
out=$("$MYGIT" commit -m "master line" 2>&1)
cm=$(sed -n 's/^\[[^] ]* \([0-9a-f]\{7\}\)\].*/\1/p' <<<"$out")
mout=$("$MYGIT" merge feat-b 2>&1)
mm=$(sed -n 's/^\[[^] ]* \([0-9a-f]\{7\}\)\].*/\1/p' <<<"$mout")
out=$("$MYGIT" blame mb.txt 2>&1)
check "merge keeps base lines with the base" "$b0" "$(sed -n '1p' <<<"$out")"
check "feature edit credits the feature commit" "$cf" "$(sed -n '2p' <<<"$out")"
check "master edit credits the master commit" "$cm" "$(sed -n '4p' <<<"$out")"
check "merge commit owns no line" "0" "$(grep -c "$mm" <<<"$out")"
"$MYGIT" branch -d feat-b >/dev/null

# conflict resolution: the line no parent carries belongs to the merge
printf '1\n2\n3\n' > rc.txt
"$MYGIT" add rc.txt >/dev/null
out=$("$MYGIT" commit -m "rc base" 2>&1)
r0=$(sed -n 's/^\[[^] ]* \([0-9a-f]\{7\}\)\].*/\1/p' <<<"$out")
"$MYGIT" checkout -b rival-b >/dev/null
printf '1\nRIVAL\n3\n' > rc.txt
"$MYGIT" add rc.txt >/dev/null
"$MYGIT" commit -m "rival line" >/dev/null
"$MYGIT" checkout master >/dev/null
printf '1\nMASTER\n3\n' > rc.txt
"$MYGIT" add rc.txt >/dev/null
"$MYGIT" commit -m "master line" >/dev/null
"$MYGIT" merge rival-b >/dev/null 2>&1
printf '1\nBOTH\n3\n' > rc.txt
"$MYGIT" add rc.txt >/dev/null
out=$("$MYGIT" commit -m "resolve both" 2>&1)
rm_hash=$(sed -n 's/^\[[^] ]* \([0-9a-f]\{7\}\)\].*/\1/p' <<<"$out")
out=$("$MYGIT" blame rc.txt 2>&1)
check "resolution belongs to the merge commit" "$rm_hash" "$(sed -n '2p' <<<"$out")"
check "untouched conflict lines keep the base" "$r0" "$(sed -n '1p' <<<"$out")"
"$MYGIT" branch -d rival-b >/dev/null

# guards and exit codes
"$MYGIT" blame ghost.txt >/dev/null 2>&1; rc=$?; expect_fail "blame of an untracked file exits nonzero" "$rc"
out=$("$MYGIT" blame ghost.txt 2>&1); check "blame names the missing file" "not tracked by HEAD" "$out"
out=$("$MYGIT" blame story.txt no-such-rev 2>&1); check "blame rejects a bad revision" "not a branch, a tag, a remote-tracking ref or a commit" "$out"
"$MYGIT" blame story.txt >/dev/null 2>&1; rc=$?; expect_ok "blame exits zero" "$rc"

# drift: blame reads committed content and says so - the note goes to
# stderr, stdout keeps only the blame lines with attribution unchanged
printf 'alpha\nBETA\ngamma\ndrifted\n' > story.txt
out=$("$MYGIT" blame story.txt 2>blame.err)
check "drift prints a note on stderr" "differs on disk" "$(cat blame.err)"
check "stdout stays clean of notes" "0" "$(grep -c 'differs on disk' <<<"$out")"
check "drift does not change attribution" "$c2" "$(sed -n '2p' <<<"$out")"
"$MYGIT" restore story.txt >/dev/null

# ---- rename-aware merge ------------------------------------------------
# a file renamed on one side while the other side keeps working: the
# detector pairs vanished/appeared paths (git's 50% similarity idea) and
# the edits follow the rename instead of a phantom delete plus add
mkdir rename-lab && cd rename-lab || exit 1

# 1) ours renames and edits the top, theirs edits the bottom of the old name
mkdir ren-edit && cd ren-edit || exit 1
"$MYGIT" init >/dev/null
printf 'alpha\nbeta\ngamma\ndelta\nepsilon\n' > story.txt
"$MYGIT" add story.txt >/dev/null
"$MYGIT" commit -m base >/dev/null
"$MYGIT" checkout -b side >/dev/null
"$MYGIT" rm --cached story.txt >/dev/null
mv story.txt tale.txt
printf 'ALPHA-side\nbeta\ngamma\ndelta\nepsilon\n' > tale.txt
"$MYGIT" add tale.txt >/dev/null
"$MYGIT" commit -m "rename and a top edit" >/dev/null
"$MYGIT" checkout master >/dev/null
printf 'alpha\nbeta\ngamma\ndelta\nEPSILON-main\n' > story.txt
"$MYGIT" add story.txt >/dev/null
"$MYGIT" commit -m "a bottom edit" >/dev/null
out=$("$MYGIT" merge side 2>&1); rc=$?
expect_ok "rename with edits on both sides merges clean" "$rc"
check "merge follows the rename into the new name" "Auto-merging tale.txt" "$out"
check "their top edit landed through the rename" "ALPHA-side" "$(head -1 tale.txt)"
check "our bottom edit landed through the rename" "EPSILON-main" "$(tail -1 tale.txt)"
check_missing "the old name leaves the tree" "story.txt"
out=$("$MYGIT" log 2>&1); check "rename merge records two parents" "Merge:   " "$out"
cd ..

# 2) theirs renames a file we never touch: silent, like git
mkdir ren-silent && cd ren-silent || exit 1
"$MYGIT" init >/dev/null
printf 'alpha\nbeta\n' > old.txt
printf 'anchor\n' > anchor.txt
"$MYGIT" add old.txt anchor.txt >/dev/null
"$MYGIT" commit -m base >/dev/null
"$MYGIT" checkout -b feature >/dev/null
"$MYGIT" rm --cached old.txt >/dev/null
mv old.txt new.txt
"$MYGIT" add new.txt >/dev/null
"$MYGIT" commit -m "pure rename" >/dev/null
"$MYGIT" checkout master >/dev/null
printf 'anchor-main\n' > anchor.txt
"$MYGIT" add anchor.txt >/dev/null
"$MYGIT" commit -m "master work" >/dev/null
out=$("$MYGIT" merge feature 2>&1); rc=$?
expect_ok "one-sided rename merges clean" "$rc"
check "pure rename stays quiet" "0" "$(grep -cE 'Auto-merging (old|new)\.txt' <<<"$out")"
check "pure rename reports no conflict" "0" "$(grep -c CONFLICT <<<"$out")"
check_file "the new name is on disk" "new.txt"
check_missing "the old name is gone" "old.txt"
check "content survived the rename" "alpha beta" "$(tr '\n' ' ' < new.txt)"
cd ..

# 3) both sides rename the same file to different names
mkdir ren-rr && cd ren-rr || exit 1
"$MYGIT" init >/dev/null
printf 'x1\nx2\nx3\nx4\nx5\nx6\nx7\nx8\nx9\nx10\n' > src.txt
"$MYGIT" add src.txt >/dev/null
"$MYGIT" commit -m base >/dev/null
"$MYGIT" checkout -b lefter >/dev/null
"$MYGIT" rm --cached src.txt >/dev/null
mv src.txt left.txt
"$MYGIT" add left.txt >/dev/null
"$MYGIT" commit -m "to left" >/dev/null
"$MYGIT" checkout master >/dev/null
"$MYGIT" checkout -b righter >/dev/null
"$MYGIT" rm --cached src.txt >/dev/null
mv src.txt right.txt
"$MYGIT" add right.txt >/dev/null
"$MYGIT" commit -m "to right" >/dev/null
"$MYGIT" checkout lefter >/dev/null
out=$("$MYGIT" merge righter 2>&1); rc=$?
expect_fail "rename/rename conflicts" "$rc"
check "the conflict names both targets" "renamed to left.txt in HEAD and right.txt in righter" "$out"
check_file "our rename stays on disk" "left.txt"
check_file "their rename lands on disk" "right.txt"
out=$("$MYGIT" status 2>&1)
check "status lists our unmerged name" "both modified: left.txt" "$out"
check "status lists their unmerged name" "both modified: right.txt" "$out"
"$MYGIT" merge --abort >/dev/null
check_missing "abort removes their rename" "right.txt"
check_file "abort keeps our rename" "left.txt"
cd ..

# 4) ours renamed, theirs deleted the old name
mkdir ren-rd && cd ren-rd || exit 1
"$MYGIT" init >/dev/null
printf 'p1\np2\np3\np4\np5\np6\np7\np8\np9\np10\n' > orig.txt
printf 'anchor\n' > anchor.txt
"$MYGIT" add orig.txt anchor.txt >/dev/null
"$MYGIT" commit -m base >/dev/null
"$MYGIT" checkout -b eraser >/dev/null
"$MYGIT" rm orig.txt >/dev/null
"$MYGIT" commit -m "delete it" >/dev/null
"$MYGIT" checkout master >/dev/null
"$MYGIT" checkout -b keeper >/dev/null
"$MYGIT" rm --cached orig.txt >/dev/null
mv orig.txt moved.txt
"$MYGIT" add moved.txt >/dev/null
"$MYGIT" commit -m "rename" >/dev/null
out=$("$MYGIT" merge eraser 2>&1); rc=$?
expect_fail "rename/delete conflicts" "$rc"
check "the conflict names both names" "orig.txt renamed to moved.txt in HEAD, but deleted in eraser" "$out"
out=$("$MYGIT" status 2>&1)
check "status blames their deletion" "deleted by them: moved.txt" "$out"
check_file "the rename survives the conflict" "moved.txt"
out=$("$MYGIT" merge --abort 2>&1)
check_file "abort keeps our rename" "moved.txt"
out=$("$MYGIT" status 2>&1)
check "abort clears the merge state" "nothing to commit, working tree clean" "$out"
cd ..

# 5) theirs renamed, ours deleted the old name: resolvable
mkdir ren-rd2 && cd ren-rd2 || exit 1
"$MYGIT" init >/dev/null
printf 'p1\np2\np3\np4\np5\np6\np7\np8\np9\np10\n' > orig.txt
printf 'anchor\n' > anchor.txt
"$MYGIT" add orig.txt anchor.txt >/dev/null
"$MYGIT" commit -m base >/dev/null
"$MYGIT" checkout -b mover >/dev/null
"$MYGIT" rm --cached orig.txt >/dev/null
mv orig.txt moved.txt
"$MYGIT" add moved.txt >/dev/null
"$MYGIT" commit -m "rename" >/dev/null
"$MYGIT" checkout master >/dev/null
"$MYGIT" rm orig.txt >/dev/null
"$MYGIT" commit -m "delete" >/dev/null
out=$("$MYGIT" merge mover 2>&1); rc=$?
expect_fail "their rename over our delete conflicts" "$rc"
check "the conflict names their rename" "orig.txt renamed to moved.txt in mover, but deleted in HEAD" "$out"
out=$("$MYGIT" status 2>&1)
check "status blames our deletion" "deleted by us:   moved.txt" "$out"
check_file "their rename waits in the tree" "moved.txt"
"$MYGIT" add moved.txt >/dev/null
"$MYGIT" commit -m "keep the rename" >/dev/null; rc=$?
expect_ok "staging the rename resolves the merge" "$rc"
out=$("$MYGIT" log 2>&1)
check "the resolution records two parents" "Merge:   " "$out"
cd ..

# 6) both sides land on the same new name, one of them edited
mkdir ren-same && cd ren-same || exit 1
"$MYGIT" init >/dev/null
printf 'q1\nq2\nq3\nq4\nq5\nq6\nq7\nq8\n' > shared.txt
"$MYGIT" add shared.txt >/dev/null
"$MYGIT" commit -m base >/dev/null
"$MYGIT" checkout -b x >/dev/null
"$MYGIT" rm --cached shared.txt >/dev/null
mv shared.txt final.txt
"$MYGIT" add final.txt >/dev/null
"$MYGIT" commit -m "rename on x" >/dev/null
"$MYGIT" checkout master >/dev/null
"$MYGIT" checkout -b y >/dev/null
"$MYGIT" rm --cached shared.txt >/dev/null
mv shared.txt final.txt
printf 'q1\nq2\nq3\nq4\nq5\nq6\nq7\nq8\nY-TAIL\n' > final.txt
"$MYGIT" add final.txt >/dev/null
"$MYGIT" commit -m "rename and edit on y" >/dev/null
"$MYGIT" checkout x >/dev/null
out=$("$MYGIT" merge y 2>&1); rc=$?
expect_ok "same-target renames merge clean" "$rc"
check "the edit rides the shared rename" "Y-TAIL" "$(tail -1 final.txt)"
check_missing "the old name stays gone" "shared.txt"
cd ..

# 7) a rewrite past the similarity bar is NOT a rename
mkdir ren-weak && cd ren-weak || exit 1
"$MYGIT" init >/dev/null
printf 'a\nb\nc\nd\ne\nf\ng\nh\n' > keep.txt
"$MYGIT" add keep.txt >/dev/null
"$MYGIT" commit -m base >/dev/null
"$MYGIT" checkout -b other >/dev/null
"$MYGIT" rm keep.txt >/dev/null
printf 'totally\ndifferent\ncontent\nhere\nnow\n' > fresh.txt
"$MYGIT" add fresh.txt >/dev/null
"$MYGIT" commit -m "delete and add" >/dev/null
"$MYGIT" checkout master >/dev/null
printf 'a\nb\nc\nd\ne\nf\ng\nEDITED\n' > keep.txt
"$MYGIT" add keep.txt >/dev/null
"$MYGIT" commit -m "edit" >/dev/null
out=$("$MYGIT" merge other 2>&1); rc=$?
expect_fail "unrelated delete plus add still conflicts" "$rc"
check "weak similarity keeps the old conflict" "CONFLICT (modify/delete): keep.txt" "$out"
"$MYGIT" merge --abort >/dev/null
out=$("$MYGIT" status 2>&1)
check "abort after the fallback conflict" "nothing to commit, working tree clean" "$out"
cd ..

# 8) the other side keeps the old name and adds the new one itself:
#    no pairing - the honest add/add conflict, not a swallowed copy
mkdir ren-collision && cd ren-collision || exit 1
"$MYGIT" init >/dev/null
printf 'v1\nv2\nv3\nv4\nv5\nv6\nv7\nv8\nv9\nv10\n' > base.txt
"$MYGIT" add base.txt >/dev/null
"$MYGIT" commit -m base >/dev/null
"$MYGIT" checkout -b twin >/dev/null
"$MYGIT" rm --cached base.txt >/dev/null
mv base.txt clone.txt
"$MYGIT" add clone.txt >/dev/null
"$MYGIT" commit -m "rename to clone" >/dev/null
"$MYGIT" checkout master >/dev/null
printf 'v1\nv2\nv3\nv4\nv5\nv6\nv7\nv8\nv9\nv10\nMASTER-EDIT\n' > clone.txt
"$MYGIT" add clone.txt >/dev/null
"$MYGIT" commit -m "independent add" >/dev/null
out=$("$MYGIT" merge twin 2>&1); rc=$?
expect_fail "independent add over a rename stays honest" "$rc"
check "the collision surfaces as add/add" "CONFLICT (content): Merge conflict in clone.txt" "$out"
check_missing "their untouched old name still gets deleted" "base.txt"
"$MYGIT" merge --abort >/dev/null
out=$("$MYGIT" status 2>&1)
check "abort clears the collision" "nothing to commit, working tree clean" "$out"
cd ..
cd ..

# ---- revert: an inverse commit ------------------------------------------
# a commit that adds a file un-adds it
revert_log_before=$("$MYGIT" log --oneline | grep -c '^\* ')
echo revert-base > revert-base.txt
"$MYGIT" add revert-base.txt >/dev/null
"$MYGIT" commit -m "revert base" >/dev/null
echo fresh > fresh.txt
"$MYGIT" add fresh.txt >/dev/null
"$MYGIT" commit -m "fresh arrives" >/dev/null
fresh_id=$("$MYGIT" log --oneline | awk 'NR==1{print $2}')
"$MYGIT" revert "$fresh_id" >/dev/null 2>&1; rc=$?; expect_ok "revert of an add exits zero" "$rc"
check_missing "revert un-added the fresh file" "fresh.txt"
out=$("$MYGIT" log --oneline 2>&1)
check "revert commit names the undone change" 'Revert "fresh arrives"' "$out"
revert_log_after=$(grep -c '^\* ' <<<"$out")
# two ordinary commits in between, then exactly one revert commit
check "revert adds exactly one commit" "$((revert_log_before + 3))" "$revert_log_after"
out=$("$MYGIT" status 2>&1); check "clean revert leaves tree clean" "nothing added to commit" "$out"

# a commit that deletes a file restores it
echo victim > victim.txt
"$MYGIT" add victim.txt >/dev/null
"$MYGIT" commit -m "victim arrives" >/dev/null
"$MYGIT" rm victim.txt >/dev/null
"$MYGIT" commit -m "victim deleted" >/dev/null
drop_id=$("$MYGIT" log --oneline | awk 'NR==1{print $2}')
"$MYGIT" revert "$drop_id" >/dev/null 2>&1; rc=$?; expect_ok "revert of a deletion exits zero" "$rc"
check_file "revert restored the deleted file" "victim.txt"
out=$(cat victim.txt); check "restored file holds its old content" "victim" "$out"

# a commit that edits a file re-winds that edit; an independent edit
# elsewhere in the file survives the three-way merge
printf 'r1\nr2\nr3\nr4\nr5\n' > doc.txt
"$MYGIT" add doc.txt >/dev/null
"$MYGIT" commit -m "doc base" >/dev/null
printf 'r1\nr2\nEDITED\nr4\nr5\n' > doc.txt
"$MYGIT" add doc.txt >/dev/null
"$MYGIT" commit -m "doc edited" >/dev/null
edit_id=$("$MYGIT" log --oneline | awk 'NR==1{print $2}')
printf 'r1\nr2\nEDITED\nr4\nTAIL\n' > doc.txt
"$MYGIT" add doc.txt >/dev/null
"$MYGIT" commit -m "tail added after" >/dev/null
"$MYGIT" revert "$edit_id" >/dev/null 2>&1; rc=$?; expect_ok "revert over an independent edit exits zero" "$rc"
out=$(cat doc.txt)
check "reverted edit is unwound" "r3" "$out"
check "the later independent edit survives" "TAIL" "$out"
markers=$(grep -c '<<<<<<<' <<<"$out"); check "clean revert left no markers" "0" "$markers"

# a second revert of the same edit has nothing left to undo
"$MYGIT" revert "$edit_id" >/dev/null 2>&1; rc=$?; expect_fail "second revert of the same edit exits nonzero" "$rc"

# a touching edit turns into a real conflict, resolved like a merge's
printf 'v1\nv2\nv3\n' > clash.txt
"$MYGIT" add clash.txt >/dev/null
"$MYGIT" commit -m "clash base" >/dev/null
printf 'v1\nTHE-COMMIT\nv3\n' > clash.txt
"$MYGIT" add clash.txt >/dev/null
"$MYGIT" commit -m "clash edit" >/dev/null
clash_id=$("$MYGIT" log --oneline | awk 'NR==1{print $2}')
printf 'v1\nHEAD-AFTER\nv3\n' > clash.txt
"$MYGIT" add clash.txt >/dev/null
"$MYGIT" commit -m "clash moved on" >/dev/null
"$MYGIT" revert "$clash_id" >/dev/null 2>&1; rc=$?; expect_fail "conflicted revert exits nonzero" "$rc"
out=$(cat clash.txt)
check "revert conflict carries ours marker" "<<<<<<< HEAD" "$out"
check "revert conflict names the parent side" ">>>>>>> parent of" "$out"
check "ours content inside the conflict" "HEAD-AFTER" "$out"
markers=$(grep -c 'THE-COMMIT' <<<"$out"); check "the commit's own line stays out" "0" "$markers"
check "theirs is the pre-commit line" "v2" "$out"
out=$("$MYGIT" status 2>&1)
check "status lists the unmerged revert path" "Unmerged paths:" "$out"
check "non-merge conflict points at commit -m" "'mygit commit -m' the result" "$out"
"$MYGIT" commit -m "too early" >/dev/null 2>&1; rc=$?; expect_fail "commit refused mid-revert-conflict" "$rc"
printf 'v1\nRESOLVED\nv3\n' > clash.txt
"$MYGIT" add clash.txt >/dev/null
"$MYGIT" commit -m "manual clash resolve" >/dev/null 2>&1; rc=$?; expect_ok "resolve commit after conflicted revert" "$rc"
out=$("$MYGIT" show HEAD 2>&1)
parents=$(grep -c '^parent ' <<<"$out"); check "revert resolution has a single parent" "1" "$parents"
check_missing "resolved revert leaves no conflicts file" ".mygit/conflicts"

# merge commits refuse to revert without -m; -m picks the parent line
printf 'm1\nm2\nm3\nm4\nm5\n' > shared-rev.txt
"$MYGIT" add shared-rev.txt >/dev/null
"$MYGIT" commit -m "merge-rev base" >/dev/null
"$MYGIT" checkout -b reverter >/dev/null
printf 'm1\nm2\nFROM-SIDE\nm4\nm5\n' > shared-rev.txt
"$MYGIT" add shared-rev.txt >/dev/null
"$MYGIT" commit -m "side edit" >/dev/null
"$MYGIT" checkout master >/dev/null
printf 'm1\nm2\nm3\nm4\nFROM-MASTER\n' > shared-rev.txt
"$MYGIT" add shared-rev.txt >/dev/null
"$MYGIT" commit -m "master edit" >/dev/null
"$MYGIT" merge reverter >/dev/null 2>&1; rc=$?; expect_ok "the merge battery's merge is clean" "$rc"
merge_rev_id=$("$MYGIT" log --oneline | awk 'NR==1{print $2}')
"$MYGIT" revert "$merge_rev_id" >/dev/null 2>&1; rc=$?; expect_fail "merge revert without -m refused" "$rc"
out=$("$MYGIT" revert "$merge_rev_id" 2>&1); check "refusal explains the -m choice" "pass -m 1 (or -m 2)" "$out"
"$MYGIT" revert -m 1 "$merge_rev_id" >/dev/null 2>&1; rc=$?; expect_ok "revert -m 1 exits zero" "$rc"
out=$(cat shared-rev.txt)
check "-m 1 unwound the side line" "$(grep -c 'FROM-SIDE' <<<"$out")" "0"
check "-m 1 keeps the master line" "FROM-MASTER" "$out"
"$MYGIT" revert -m 2 "$merge_rev_id" >/dev/null 2>&1; rc=$?; expect_ok "revert -m 2 exits zero" "$rc"
out=$(cat shared-rev.txt)
check "-m 2 unwound the master line" "$(grep -c 'FROM-MASTER' <<<"$out")" "0"
check "-m 2 keeps our middle content" "m3" "$out"
"$MYGIT" revert -m 3 "$merge_rev_id" >/dev/null 2>&1; rc=$?; expect_fail "-m 3 is a usage error" "$rc"

# the guards: dirty tree, bad revision, -m on a plain commit
echo messy > shared-rev.txt
"$MYGIT" revert "$merge_rev_id" >/dev/null 2>&1; rc=$?; expect_fail "revert on a dirty tree refused" "$rc"
"$MYGIT" restore shared-rev.txt >/dev/null
"$MYGIT" revert no-such-thing >/dev/null 2>&1; rc=$?; expect_fail "revert of a bad revision refused" "$rc"
out=$("$MYGIT" revert no-such-thing 2>&1); check "bad revision explains itself" "bad revision" "$out"
"$MYGIT" tag plain-tag
"$MYGIT" revert -m 1 plain-tag >/dev/null 2>&1; rc=$?; expect_fail "-m on a non-merge refused" "$rc"
out=$("$MYGIT" revert -m 1 plain-tag 2>&1); check "non-merge -m refusal explains" "-m makes no sense" "$out"

# reverting through a tag and through a commit prefix
echo tagged-content > tagged.txt
"$MYGIT" add tagged.txt >/dev/null
"$MYGIT" commit -m "tagged commit" >/dev/null
"$MYGIT" tag rev-tag
"$MYGIT" revert rev-tag >/dev/null 2>&1; rc=$?; expect_ok "revert via a tag exits zero" "$rc"
check_missing "revert via tag un-added the file" "tagged.txt"
echo pfx > pfx.txt
"$MYGIT" add pfx.txt >/dev/null
"$MYGIT" commit -m "prefix target" >/dev/null
pfx_id=$("$MYGIT" log --oneline | awk 'NR==1{print $2}')
"$MYGIT" revert "${pfx_id:0:4}" >/dev/null 2>&1; rc=$?; expect_ok "revert accepts a commit prefix" "$rc"
check_missing "prefix revert un-added the file" "pfx.txt"
out=$("$MYGIT" help 2>&1); check "help documents revert" "revert <hash|tag>" "$out"

# ---- grep: literal search over tracked files ---------------------------
# the index decides what is searched, so untracked and ignored bytes are
# out of the picture by construction; the working tree is what gets read
mkdir -p grepdir/nested
printf 'needle-A on line one\nplain middle line\nneedle-A again\n' > grepdir/a.txt
printf 'needle-B lives here\n' > grepdir/nested/b.txt
printf 'needle-A\x00binary tail bytes\n' > grepdir/c.bin
"$MYGIT" add grepdir >/dev/null

out=$("$MYGIT" grep needle-A); rc=$?
expect_ok "grep with a match exits zero" "$rc"
check "grep reports path:line:text" "grepdir/a.txt:1:needle-A on line one" "$out"
check "each hit carries its own line number" "grepdir/a.txt:3:needle-A again" "$out"
out=$("$MYGIT" grep "plain middle")
check "a plain substring matches mid-line" "grepdir/a.txt:2:plain middle line" "$out"
out=$("$MYGIT" grep "line one")
check "a pattern with spaces matches literally" "grepdir/a.txt:1:needle-A on line one" "$out"
out=$("$MYGIT" grep needle-A)
check "a binary file is named once, not dumped" "Binary file grepdir/c.bin matches" "$out"
out=$(grep -c "binary tail bytes" <<<"$out")
check "binary bytes stay hidden" "0" "$out"
out=$("$MYGIT" grep "binary tail")
check "a needle only inside binary bytes gets the verdict" "Binary file grepdir/c.bin matches" "$out"
"$MYGIT" grep needle-A >/dev/null 2>&1; rc=$?
expect_ok "a binary verdict still counts as found" "$rc"
check_empty "grep prints nothing when nothing matches" "$("$MYGIT" grep zebra-needle)"
"$MYGIT" grep zebra-needle >/dev/null 2>&1; rc=$?
expect_fail "grep with no match exits one" "$rc"
out=$("$MYGIT" grep NEEDLE-A)
check_empty "grep is case-sensitive" "$out"

# the prefix narrows the walk to the paths that start with it
out=$("$MYGIT" grep needle-B grepdir/nested/)
check "a path prefix filters the walk" "grepdir/nested/b.txt:1:needle-B lives here" "$out"
out=$(grep -c "grepdir/a.txt" <<<"$out")
check "the prefix keeps sibling paths out" "0" "$out"
check_empty "a prefix that matches nothing prints nothing" "$("$MYGIT" grep needle-A no-such/)"
"$MYGIT" grep needle-A no-such/ >/dev/null 2>&1; rc=$?
expect_fail "a prefix that matches nothing exits one" "$rc"

# untracked and ignored bytes never enter the walk
printf 'UNTRACKED-NEEDLE\n' > stray-grep.txt
echo "*.ign" >> .mygitignore
printf 'IGNORED-NEEDLE\n' > skipme.ign
check_empty "untracked files are never searched" "$("$MYGIT" grep UNTRACKED-NEEDLE)"
check_empty "ignored files are never searched" "$("$MYGIT" grep IGNORED-NEEDLE)"

# a tracked path missing from disk has nothing to read
printf 'GHOST-NEEDLE\n' > ghosted.txt
"$MYGIT" add ghosted.txt >/dev/null
rm ghosted.txt
check_empty "a tracked file missing from disk is skipped" "$("$MYGIT" grep GHOST-NEEDLE)"
"$MYGIT" grep GHOST-NEEDLE >/dev/null 2>&1; rc=$?
expect_fail "the skipped file leaves an empty result, exit one" "$rc"
"$MYGIT" rm --cached ghosted.txt >/dev/null

# repeated occurrences on one line collapse to a single report
printf 'twice twice twice\n' > echoer.txt
"$MYGIT" add echoer.txt >/dev/null
out=$("$MYGIT" grep twice)
check "every occurrence on a line is one reported line" "echoer.txt:1:twice twice twice" "$out"

# grep reads the index, not the commit chain: it works pre-commit
mkdir -p grep-fresh && cd grep-fresh
"$MYGIT" init >/dev/null
printf 'FRESH-NEEDLE here\n' > fresh.txt
"$MYGIT" add fresh.txt >/dev/null
out=$("$MYGIT" grep FRESH-NEEDLE)
check "grep works before the first commit" "fresh.txt:1:FRESH-NEEDLE here" "$out"
cd ..

# colors stay off in pipes and come back when forced on
out=$("$MYGIT" grep needle-A)
out=$(grep -c $'\033' <<<"$out")
check "colors stay off when stdout is a pipe" "0" "$out"
out=$(MYGIT_COLOR=always "$MYGIT" grep needle-A)
check "colors come back when forced on" $'\033[36m' "$out"

# guards
"$MYGIT" grep >/dev/null 2>&1; rc=$?
expect_fail "grep without a pattern is a usage error" "$rc"
out=$("$MYGIT" grep 2>&1)
check "the missing-pattern error explains usage" "usage 'mygit grep <pattern> [path-prefix]'" "$out"
"$MYGIT" grep "" >/dev/null 2>&1; rc=$?
expect_fail "an empty pattern is refused" "$rc"
out=$("$MYGIT" grep "" 2>&1)
check "the empty-pattern refusal explains itself" "empty pattern" "$out"

# settle the index so the batteries below start from a clean tree
"$MYGIT" commit -m "grep battery" >/dev/null
out=$("$MYGIT" help 2>&1); check "help documents grep" "grep <pattern>" "$out"

# ---- cherry-pick: reapply one commit's change ---------------------------
# master edits a line after the branch forked; the pick lands exactly
# that edit on top of the branch's independent work
printf 'p1\np2\np3\n' > pick.txt
"$MYGIT" add pick.txt >/dev/null
"$MYGIT" commit -m "pick base" >/dev/null
"$MYGIT" checkout -b picker >/dev/null
"$MYGIT" checkout master >/dev/null
printf 'p1\nP2\np3\n' > pick.txt
"$MYGIT" add pick.txt >/dev/null
"$MYGIT" commit -m "pick edit lands" >/dev/null
pick_id=$("$MYGIT" log --oneline | awk 'NR==1{print $2}')
"$MYGIT" checkout picker >/dev/null
echo picker-only > picker-file.txt
"$MYGIT" add picker-file.txt >/dev/null
"$MYGIT" commit -m "picker work" >/dev/null
pick_log_before=$("$MYGIT" log --oneline | grep -c '^\* ')

"$MYGIT" cherry-pick "$pick_id" >/dev/null 2>&1; rc=$?; expect_ok "clean cherry-pick exits zero" "$rc"
check_file "cherry-pick applied the picked edit" "pick.txt"
check_file "the branch's independent work survived the pick" "picker-file.txt"
out=$(cat pick.txt)
check "pick content is the picked version" "P2" "$out"
out=$("$MYGIT" log --oneline 2>&1)
check "pick commit keeps the original message and names the source" \
    "pick edit lands (cherry picked from" "$out"
pick_log_after=$(grep -c '^\* ' <<<"$out")
check "cherry-pick adds exactly one commit" "$((pick_log_before + 1))" "$pick_log_after"
out=$("$MYGIT" show HEAD 2>&1)
parents=$(grep -c '^parent ' <<<"$out")
check "pick commit has a single parent" "1" "$parents"
out=$("$MYGIT" status 2>&1)
check "clean pick leaves the tree clean" "nothing added to commit" "$out"

# the same commit picked again has nothing left to apply
"$MYGIT" cherry-pick "$pick_id" >/dev/null 2>&1; rc=$?
expect_fail "re-picking an applied edit exits nonzero" "$rc"
out=$("$MYGIT" cherry-pick "$pick_id" 2>&1)
check "the nothing-to-pick verdict explains itself" "Nothing to pick" "$out"

# picking an add brings the file over; picking a delete removes it again
"$MYGIT" checkout master >/dev/null
echo brand-new > picked-add.txt
"$MYGIT" add picked-add.txt >/dev/null
"$MYGIT" commit -m "picked add" >/dev/null
add_id=$("$MYGIT" log --oneline | awk 'NR==1{print $2}')
"$MYGIT" rm picked-add.txt >/dev/null
"$MYGIT" commit -m "picked delete" >/dev/null
del_id=$("$MYGIT" log --oneline | awk 'NR==1{print $2}')
"$MYGIT" checkout picker >/dev/null
"$MYGIT" cherry-pick "$add_id" >/dev/null 2>&1; rc=$?
expect_ok "pick of an add exits zero" "$rc"
check_file "pick of an add materialized the file" "picked-add.txt"
"$MYGIT" cherry-pick "$del_id" >/dev/null 2>&1; rc=$?
expect_ok "pick of a delete exits zero" "$rc"
check_missing "pick of a delete removed the file" "picked-add.txt"
"$MYGIT" cherry-pick "$del_id" >/dev/null 2>&1; rc=$?
expect_fail "re-picking the delete has nothing left to apply" "$rc"

# a merge commit refuses to be picked without -m; -m takes one line
"$MYGIT" checkout master >/dev/null
"$MYGIT" checkout -b pick-side >/dev/null
echo side-pick > side-pick.txt
"$MYGIT" add side-pick.txt >/dev/null
"$MYGIT" commit -m "side pick commit" >/dev/null
"$MYGIT" checkout master >/dev/null
echo main-pick > main-pick.txt
"$MYGIT" add main-pick.txt >/dev/null
"$MYGIT" commit -m "main pick commit" >/dev/null
"$MYGIT" merge pick-side >/dev/null 2>&1
merge_pick_id=$("$MYGIT" log --oneline | awk 'NR==1{print $2}')
"$MYGIT" cherry-pick "$merge_pick_id" >/dev/null 2>&1; rc=$?
expect_fail "merge pick without -m refused" "$rc"
out=$("$MYGIT" cherry-pick "$merge_pick_id" 2>&1)
check "merge pick refusal explains -m" "pass -m 1 (or -m 2)" "$out"
"$MYGIT" cherry-pick -m 3 "$merge_pick_id" >/dev/null 2>&1; rc=$?
expect_fail "-m 3 is a usage error" "$rc"
out=$("$MYGIT" cherry-pick -m 3 "$merge_pick_id" 2>&1)
check "-m 3 refusal explains usage" "usage 'mygit cherry-pick" "$out"

# -m 2 onto the side line carries the first parent's work across
"$MYGIT" checkout pick-side >/dev/null
"$MYGIT" cherry-pick -m 2 "$merge_pick_id" >/dev/null 2>&1; rc=$?
expect_ok "merge pick with -m 2 exits zero" "$rc"
check_file "-m 2 pick carried the other parent's file" "main-pick.txt"
out=$("$MYGIT" log --oneline | head -1)
check "-m 2 pick keeps the merge message" \
    "Merge branch 'pick-side' (cherry picked from" "$out"
out=$("$MYGIT" show HEAD 2>&1)
parents=$(grep -c '^parent ' <<<"$out")
check "-m 2 pick has a single parent" "1" "$parents"
# the first parent's line is fully carried now: nothing left to take
"$MYGIT" cherry-pick -m 1 "$merge_pick_id" >/dev/null 2>&1; rc=$?
expect_fail "-m 1 of a fully carried line reports nothing to pick" "$rc"

# a touching edit on both sides conflicts honestly; --abort backs out
"$MYGIT" checkout picker >/dev/null
"$MYGIT" checkout -b pick-clash >/dev/null
printf 'c1\nc2\nc3\n' > clash-pick.txt
"$MYGIT" add clash-pick.txt >/dev/null
"$MYGIT" commit -m "clash pick base" >/dev/null
clash_base_id=$("$MYGIT" log --oneline | awk 'NR==1{print $2}')
# master receives the shared file through a pick of its own, then both
# sides edit the same line
"$MYGIT" checkout master >/dev/null
"$MYGIT" cherry-pick "$clash_base_id" >/dev/null 2>&1; rc=$?
expect_ok "seeding the other branch via a pick exits zero" "$rc"
printf 'c1\nMAIN-EDIT\nc3\n' > clash-pick.txt
"$MYGIT" add clash-pick.txt >/dev/null
"$MYGIT" commit -m "clash main edit" >/dev/null
main_clash_id=$("$MYGIT" log --oneline | awk 'NR==1{print $2}')
"$MYGIT" checkout pick-clash >/dev/null
printf 'c1\nSIDE-EDIT\nc3\n' > clash-pick.txt
"$MYGIT" add clash-pick.txt >/dev/null
"$MYGIT" commit -m "clash side edit" >/dev/null
"$MYGIT" cherry-pick "$main_clash_id" >/dev/null 2>&1; rc=$?
expect_fail "conflicted cherry-pick exits nonzero" "$rc"
out=$(cat clash-pick.txt)
check "pick conflict carries ours marker" "<<<<<<< HEAD" "$out"
check "the picked side's line is in the markers" "MAIN-EDIT" "$out"
check "ours content inside the conflict" "SIDE-EDIT" "$out"
out=$("$MYGIT" status 2>&1)
check "status lists the unmerged pick path" "Unmerged paths:" "$out"
check "status names the cherry-pick in progress" \
    "You are currently cherry-picking commit" "$out"
check "non-merge conflict points at commit -m" "'mygit commit -m' the result" "$out"
"$MYGIT" commit -m "too early" >/dev/null 2>&1; rc=$?
expect_fail "commit refused mid-pick-conflict" "$rc"

# --abort backs the whole pick out; state is gone either way
"$MYGIT" cherry-pick --abort >/dev/null 2>&1; rc=$?
expect_ok "cherry-pick --abort exits zero" "$rc"
out=$(cat clash-pick.txt)
check "abort restored the branch's line" "SIDE-EDIT" "$out"
out=$("$MYGIT" status 2>&1)
check "abort leaves nothing staged" "nothing added to commit" "$out"
check_missing "abort cleared the pick state" ".mygit/CHERRY_PICK_HEAD"
"$MYGIT" cherry-pick --abort >/dev/null 2>&1; rc=$?
expect_fail "abort with no pick in progress refused" "$rc"
out=$("$MYGIT" cherry-pick --abort 2>&1)
check "the abort refusal explains itself" "no cherry-pick in progress" "$out"

# redo the pick, resolve by hand; the resolution commit is single-parent
"$MYGIT" cherry-pick "$main_clash_id" >/dev/null 2>&1
printf 'c1\nRESOLVED\nc3\n' > clash-pick.txt
"$MYGIT" add clash-pick.txt >/dev/null
"$MYGIT" commit -m "resolve pick" >/dev/null 2>&1; rc=$?
expect_ok "resolve commit after conflicted pick" "$rc"
out=$("$MYGIT" show HEAD 2>&1)
parents=$(grep -c '^parent ' <<<"$out")
check "pick resolution has a single parent" "1" "$parents"
check_missing "resolved pick leaves no state file" ".mygit/CHERRY_PICK_HEAD"
check_missing "resolved pick leaves no conflicts file" ".mygit/conflicts"

# guards: dirty tree, bad revision, -m on a plain commit
printf 'c1\nUNTIDY\nc3\n' > clash-pick.txt
"$MYGIT" cherry-pick "$add_id" >/dev/null 2>&1; rc=$?
expect_fail "cherry-pick on a dirty tree refused" "$rc"
out=$("$MYGIT" cherry-pick "$add_id" 2>&1)
check "the dirty-tree refusal explains itself" "commit or 'mygit restore' them first" "$out"
"$MYGIT" restore clash-pick.txt >/dev/null
"$MYGIT" cherry-pick no-such-thing >/dev/null 2>&1; rc=$?
expect_fail "pick of a bad revision refused" "$rc"
out=$("$MYGIT" cherry-pick no-such-thing 2>&1)
check "bad revision explains itself" "bad revision" "$out"
"$MYGIT" cherry-pick -m 1 "$pick_id" >/dev/null 2>&1; rc=$?
expect_fail "-m on a non-merge refused" "$rc"
out=$("$MYGIT" cherry-pick -m 1 "$pick_id" 2>&1)
check "non-merge -m refusal explains" "-m makes no sense" "$out"
out=$("$MYGIT" help 2>&1)
check "help documents cherry-pick" "cherry-pick <hash>" "$out"

# ---- exit codes --------------------------------------------------------
# errors must be visible to scripts, not just printed
"$MYGIT" status >/dev/null 2>&1; rc=$?; expect_ok "status exits zero" "$rc"
"$MYGIT" diff >/dev/null 2>&1; rc=$?; expect_ok "diff exits zero" "$rc"
"$MYGIT" log >/dev/null 2>&1; rc=$?; expect_ok "log exits zero" "$rc"
"$MYGIT" cat-file "$obj" >/dev/null 2>&1; rc=$?; expect_ok "cat-file of a known object exits zero" "$rc"
"$MYGIT" checkout no-such-thing >/dev/null 2>&1; rc=$?; expect_fail "bad checkout exits nonzero" "$rc"
"$MYGIT" add ghost.txt >/dev/null 2>&1; rc=$?; expect_fail "add of a missing file exits nonzero" "$rc"
"$MYGIT" commit -m "nothing staged" >/dev/null 2>&1; rc=$?; expect_fail "commit with an unchanged tree exits nonzero" "$rc"
"$MYGIT" rm never-here.txt >/dev/null 2>&1; rc=$?; expect_fail "rm of an untracked file exits nonzero" "$rc"
"$MYGIT" tag v0.9 >/dev/null 2>&1; rc=$?; expect_fail "duplicate tag exits nonzero" "$rc"
"$MYGIT" branch master >/dev/null 2>&1; rc=$?; expect_fail "duplicate branch exits nonzero" "$rc"

out=$("$MYGIT" help 2>&1); check "help lists commands" "checkout" "$out"
check "help documents merge" "merge" "$out"
check "help documents cat-file" "cat-file" "$out"
check "help documents checkout -b" "checkout -b" "$out"
check "help documents blame" "blame" "$out"

# ---- local remotes ---------------------------------------------------------
# repositories talking to each other over filesystem paths (issue #11):
# the remote table, push (fast-forward only, a checked-out remote follows
# like git's updateInstead), fetch into tracking refs, pull as fetch plus
# the three-way merge. Self-contained lab: origin starts empty, the local
# checkout carries one commit
rm -rf remote-lab
mkdir remote-lab
cd remote-lab || exit 1

"$MYGIT" remote >/dev/null 2>&1; rc=$?; expect_fail "remote outside a repo exits nonzero" "$rc"
"$MYGIT" init >/dev/null
printf 'local base\n' > base.txt
"$MYGIT" add base.txt >/dev/null
"$MYGIT" commit -m "base" >/dev/null

out=$("$MYGIT" remote 2>&1)
check "no remotes prints the way out" "no remotes configured" "$out"
"$MYGIT" push nowhere >/dev/null 2>&1; rc=$?; expect_fail "push to an unknown remote exits nonzero" "$rc"
out=$("$MYGIT" push nowhere 2>&1)
check "push to an unknown remote names the fix" "no remote named 'nowhere'" "$out"
"$MYGIT" fetch >/dev/null 2>&1; rc=$?; expect_fail "fetch with no remotes exits nonzero" "$rc"
"$MYGIT" pull origin >/dev/null 2>&1; rc=$?; expect_fail "pull with no remotes exits nonzero" "$rc"

"$MYGIT" remote add "bad/name" ../origin >/dev/null 2>&1; rc=$?
expect_fail "a remote name cannot hold a slash" "$rc"
"$MYGIT" remote add origin ../not-a-repo >/dev/null 2>&1; rc=$?
expect_fail "remote add validates the path" "$rc"
out=$("$MYGIT" remote add origin ../not-a-repo 2>&1)
check "remote add explains a bad path" "not a MyGit repository" "$out"

# the remote starts as a bare checkout: initialized, no commits, so the
# first push lands as a new branch rather than fighting a foreign history
mkdir origin
(cd origin && "$MYGIT" init >/dev/null)
"$MYGIT" remote add origin origin
check_file "remote add records the table" ".mygit/remotes"
out=$("$MYGIT" remote 2>&1)
check "remote lists by name" "origin" "$out"
out=$("$MYGIT" remote -v 2>&1)
check "remote -v carries the path" $'origin\torigin' "$out"
"$MYGIT" remote add origin ../origin >/dev/null 2>&1; rc=$?
expect_fail "duplicate remote name exits nonzero" "$rc"

"$MYGIT" push origin nope >/dev/null 2>&1; rc=$?
expect_fail "push of an unknown ref exits nonzero" "$rc"
out=$("$MYGIT" push origin nope 2>&1)
check "push of an unknown ref says so" "is not a branch or tag here" "$out"

"$MYGIT" push origin >/dev/null 2>&1; rc=$?
expect_ok "push of the current branch succeeds" "$rc"
out=$("$MYGIT" push origin 2>&1)
check "push again is up to date" "Everything up-to-date" "$out"
tip=$("$MYGIT" log --oneline | head -1 | awk '{print $2}')
check_file "push created the remote ref" "origin/.mygit/refs/heads/master"
check "the remote ref points at the pushed tip" "$tip" \
    "$(cut -c1-7 origin/.mygit/refs/heads/master)"

# the remote has master checked out: the push synced its checkout, the
# local-remote reading of git's receive.denyCurrentBranch=updateInstead
check "push materializes the pushed tree in the remote checkout" \
    "local base" "$(cat origin/base.txt)"
out=$(cd origin && "$MYGIT" status 2>&1)
check "the remote checkout stays clean after a push" \
    "working tree clean" "$out"
check_file "the remote index follows the pushed tree" "origin/.mygit/index"

# fast-forward push carries the new commit and the checkout follows it
printf 'local base\ngrown\n' > base.txt
"$MYGIT" add base.txt >/dev/null
"$MYGIT" commit -m "grew" >/dev/null
out=$("$MYGIT" push origin 2>&1); rc=$?
expect_ok "a fast-forward push succeeds" "$rc"
check "the ff push moved the remote ref" "master -> master" "$out"
check "the remote checkout follows the pushed commit" "grown" "$(cat origin/base.txt)"

# the remote's own uncommitted work is never discarded
printf 'local base\ngrown\ndrafted\n' > base.txt
"$MYGIT" add base.txt >/dev/null
"$MYGIT" commit -m "drafted" >/dev/null
printf 'origin sketch\n' >> origin/base.txt
"$MYGIT" push origin >/dev/null 2>&1; rc=$?
expect_fail "push refuses a dirty remote checkout" "$rc"
out=$("$MYGIT" push origin 2>&1)
check "the refusal names the edited file" "has uncommitted edits there" "$out"
check "the remote's uncommitted edit survived the refusal" \
    "origin sketch" "$(tail -1 origin/base.txt)"
(cd origin && "$MYGIT" restore base.txt >/dev/null)
"$MYGIT" push origin >/dev/null 2>&1; rc=$?
expect_ok "push succeeds once the remote checkout is clean" "$rc"

# a staged-but-uncommitted file blocks the push just the same
printf 'staged on origin\n' > origin/staged.txt
(cd origin && "$MYGIT" add staged.txt >/dev/null)
printf 'more\n' > more.txt
"$MYGIT" add more.txt >/dev/null
"$MYGIT" commit -m "more" >/dev/null
"$MYGIT" push origin >/dev/null 2>&1; rc=$?
expect_fail "push refuses when the remote's index is ahead of its HEAD" "$rc"
out=$("$MYGIT" push origin 2>&1)
check "the staged refusal says index" "its index does not match its HEAD" "$out"
(cd origin && "$MYGIT" restore --staged staged.txt >/dev/null)
"$MYGIT" push origin >/dev/null 2>&1; rc=$?
expect_ok "push succeeds once the remote's index matches again" "$rc"

# the remote gains commits this checkout has never seen (another machine
# published): push refuses honestly, fetch brings them in, pull lands
(cd origin && printf 'published remotely\n' > remote.txt \
    && "$MYGIT" add remote.txt >/dev/null && "$MYGIT" commit -m "published" >/dev/null)
"$MYGIT" push origin >/dev/null 2>&1; rc=$?
expect_fail "push refuses commits it cannot verify" "$rc"
out=$("$MYGIT" push origin 2>&1)
check "the refusal points at fetch" "the remote has commits you do not have" "$out"
out=$("$MYGIT" fetch 2>&1) # no argument: every configured remote
check "bare fetch reports the source" "From origin" "$out"
check_file "fetch records the tracking ref" ".mygit/refs/remotes/origin/master"
check_file "fetch brought the remote's objects" ".mygit/commits/$(cut -c1-64 .mygit/refs/remotes/origin/master)"
out=$("$MYGIT" fetch origin 2>&1)
check_empty "a settled fetch is quiet" "$out"
out=$("$MYGIT" pull origin 2>&1)
check "pull fast-forwards a branch that is behind" "Fast-forward" "$out"
check "the pulled file lands" "published remotely" "$(cat remote.txt)"

# diverged: independent edits on both sides auto-merge, auto-commit
printf 'local side\n' > side.txt
"$MYGIT" add side.txt >/dev/null
"$MYGIT" commit -m "local side" >/dev/null
(cd origin && printf 'remote side\n' > away.txt \
    && "$MYGIT" add away.txt >/dev/null && "$MYGIT" commit -m "remote side" >/dev/null)
"$MYGIT" pull origin >/dev/null 2>&1; rc=$?
expect_ok "diverged pull merges cleanly" "$rc"
out=$("$MYGIT" log --oneline | head -1)
check "the pull commit names the remote" "Merge remote-tracking branch 'origin/master'" "$out"
out=$("$MYGIT" show HEAD 2>&1 | grep -c "^parent")
check "the pull commit has two parents" "2" "$out"
"$MYGIT" push origin >/dev/null 2>&1; rc=$?
expect_ok "push after the merge fast-forwards" "$rc"

# touching edits conflict, with the tracking ref as the theirs label
printf 'local wins?\n' > base.txt
"$MYGIT" add base.txt >/dev/null
"$MYGIT" commit -m "local base edit" >/dev/null
(cd origin && printf 'remote wins?\n' > base.txt \
    && "$MYGIT" add base.txt >/dev/null && "$MYGIT" commit -m "remote base edit" >/dev/null)
"$MYGIT" pull origin >/dev/null 2>&1; rc=$?
expect_fail "a touching pull conflicts" "$rc"
check "the conflict carries the markers" "<<<<<<< HEAD" "$(cat base.txt)"
check "the theirs label is the tracking ref" ">>>>>>> origin/master" "$(cat base.txt)"
out=$("$MYGIT" status 2>&1)
check "status lists the unmerged path" "Unmerged paths" "$out"
printf 'resolved\n' > base.txt
"$MYGIT" add base.txt >/dev/null
"$MYGIT" commit -m "concluded pull" >/dev/null; rc=$?
expect_ok "the resolution concludes the pull" "$rc"
out=$("$MYGIT" show HEAD 2>&1 | grep -c "^parent")
check "the pull conclusion has two parents" "2" "$out"

# tags travel by the same object copy, immovable without --force
"$MYGIT" tag shipped >/dev/null
"$MYGIT" push origin shipped >/dev/null 2>&1; rc=$?
expect_ok "pushing a tag succeeds" "$rc"
out=$("$MYGIT" push origin shipped 2>&1)
check "pushing the same tag again is up to date" "Everything up-to-date" "$out"
check_file "the remote holds the tag" "origin/.mygit/tags/shipped"
# the remote's copy moves aside: retag it at an old commit there
old=$(cd origin && "$MYGIT" log --oneline | tail -1 | awk '{print $2}')
(cd origin && "$MYGIT" tag -d shipped >/dev/null && "$MYGIT" tag shipped "$old" >/dev/null)
"$MYGIT" push origin shipped >/dev/null 2>&1; rc=$?
expect_fail "a tag the remote holds elsewhere refuses" "$rc"
out=$("$MYGIT" push origin shipped 2>&1)
check "the tag refusal explains itself" "the remote already has tag 'shipped'" "$out"
"$MYGIT" push origin shipped --force >/dev/null 2>&1; rc=$?
expect_ok "a forced tag push moves it" "$rc"
check "the remote tag now points at our target" \
    "$(cat .mygit/tags/shipped)" "$(cat origin/.mygit/tags/shipped)"

# --force overwrites a branch the local store cannot verify, loudly
(cd origin && printf 'origin only\n' > solo.txt \
    && "$MYGIT" add solo.txt >/dev/null && "$MYGIT" commit -m "origin solo" >/dev/null)
"$MYGIT" push origin >/dev/null 2>&1; rc=$?
expect_fail "the unverifiable push still refuses" "$rc"
out=$("$MYGIT" push origin --force 2>&1)
check "a forced branch push says forced update" "(forced update)" "$out"
check "the forced push moved the remote ref" \
    "$("$MYGIT" log --oneline | head -1 | awk '{print $2}')" \
    "$(cut -c1-7 origin/.mygit/refs/heads/master)"
check "the forced push synced the remote checkout" "resolved" "$(head -1 origin/base.txt)"

# remote remove forgets the name and the tracking refs it owned
"$MYGIT" remote remove origin
check_missing "remote remove clears the tracking refs" ".mygit/refs/remotes/origin"
"$MYGIT" push origin >/dev/null 2>&1; rc=$?
expect_fail "push after remote remove exits nonzero" "$rc"
out=$("$MYGIT" remote 2>&1)
check "the table is empty again" "no remotes configured" "$out"

# clone leaves the remote table behind, like every runtime state
"$MYGIT" remote add origin origin
rm -rf lab-clone
"$MYGIT" clone . lab-clone >/dev/null 2>&1; rc=$?
expect_ok "cloning a repo with remotes succeeds" "$rc"
check_missing "clone drops the remote table" "lab-clone/.mygit/remotes"

# ---------- merge speaks every ref (issue #12) ----------
# resolve_target grew a remote layer (branch -> tag -> remote -> commit)
# and merge now runs through it, so a tag, a remote-tracking ref or a
# commit id merges like a branch. Labels and auto-commit messages name
# the kind, the way git phrases them.
"$MYGIT" fetch >/dev/null 2>&1 # repopulate the tracking refs after remote remove

# the no-ops keep their shapes, whatever kind the target is
# first a local commit, so the shipped tag sits strictly behind HEAD
printf 'ahead of the tag\n' > ahead.txt
"$MYGIT" add ahead.txt >/dev/null
"$MYGIT" commit -m "ahead" >/dev/null
out=$("$MYGIT" merge shipped 2>&1)
check "a behind tag merges as up to date" "Already up to date. (shipped is behind)" "$out"
out=$("$MYGIT" merge HEAD 2>&1)
check "merging HEAD is a no-op" "Already up to date." "$out"

# a tag ahead fast-forwards like a branch ahead
"$MYGIT" checkout -b ff-tag-side >/dev/null
printf 'tagged forward\n' > tagff.txt
"$MYGIT" add tagff.txt >/dev/null
"$MYGIT" commit -m "tag me" >/dev/null
"$MYGIT" tag ff-tag >/dev/null
"$MYGIT" checkout master >/dev/null
out=$("$MYGIT" merge ff-tag 2>&1); rc=$?
expect_ok "a tag ahead fast-forwards" "$rc"
check "the fast-forward output names the ids" "Fast-forward" "$out"
check "the fast-forwarded tag content lands" "tagged forward" "$(cat tagff.txt)"

# a diverged tag merges clean, and the auto-commit names the tag
"$MYGIT" checkout -b div-tag-side >/dev/null
printf 'tag side\n' > divtag.txt
"$MYGIT" add divtag.txt >/dev/null
"$MYGIT" commit -m "tag side" >/dev/null
"$MYGIT" tag div-tag >/dev/null
"$MYGIT" checkout master >/dev/null
printf 'master side\n' > divmaster.txt
"$MYGIT" add divmaster.txt >/dev/null
"$MYGIT" commit -m "master side" >/dev/null
out=$("$MYGIT" merge div-tag 2>&1); rc=$?
expect_ok "a diverged tag merges clean" "$rc"
out=$("$MYGIT" log --oneline | head -1)
check "the tag merge commit names the tag" "Merge tag 'div-tag'" "$out"

# a commit id (and its prefix) merges; the auto-commit carries the full id
"$MYGIT" checkout -b id-side >/dev/null
printf 'id side\n' > idside.txt
"$MYGIT" add idside.txt >/dev/null
"$MYGIT" commit -m "id side" >/dev/null
cid=$(cat .mygit/refs/heads/id-side) # the full id the merge commit must name
"$MYGIT" checkout master >/dev/null
printf 'master id\n' > idmaster.txt
"$MYGIT" add idmaster.txt >/dev/null
"$MYGIT" commit -m "master id" >/dev/null
out=$("$MYGIT" merge "${cid:0:8}" 2>&1); rc=$?
expect_ok "a commit id prefix merges clean" "$rc"
out=$("$MYGIT" log --oneline | head -1)
check "the commit merge names the full id" "Merge commit '$cid'" "$out"
out=$("$MYGIT" show HEAD 2>&1 | grep -c "^parent")
check "the commit merge has two parents" "2" "$out"

# merge speaks remote-tracking refs directly - no pull required
(cd origin && printf 'track merge\n' > trackme.txt \
    && "$MYGIT" add trackme.txt >/dev/null && "$MYGIT" commit -m "track me" >/dev/null)
"$MYGIT" fetch >/dev/null 2>&1
printf 'local track\n' > localtrack.txt
"$MYGIT" add localtrack.txt >/dev/null
"$MYGIT" commit -m "local track" >/dev/null
out=$("$MYGIT" merge origin/master 2>&1); rc=$?
expect_ok "merge speaks a remote-tracking ref" "$rc"
out=$("$MYGIT" log --oneline | head -1)
check "the tracking-ref merge names the remote" "Merge remote-tracking branch 'origin/master'" "$out"

# touching edits through a tracking ref conflict with the same labels pull uses
(cd origin && printf 'origin wins\n' > clash.txt \
    && "$MYGIT" add clash.txt >/dev/null && "$MYGIT" commit -m "origin clash" >/dev/null)
"$MYGIT" fetch >/dev/null 2>&1
printf 'local wins\n' > clash.txt
"$MYGIT" add clash.txt >/dev/null
"$MYGIT" commit -m "local clash" >/dev/null
out=$("$MYGIT" merge origin/master 2>&1); rc=$?
expect_fail "a touching tracking-ref merge conflicts" "$rc"
check "the merge conflict carries markers" "<<<<<<< HEAD" "$(cat clash.txt)"
check "the merge conflict names the tracking ref" ">>>>>>> origin/master" "$(cat clash.txt)"
"$MYGIT" merge --abort >/dev/null 2>&1
check_missing "the abort left no merge state" ".mygit/MERGE_HEAD"

# the free upgrades: every resolve_target caller takes tracking refs now
out=$("$MYGIT" checkout origin/master 2>&1); rc=$?
expect_ok "checkout detaches at a tracking ref" "$rc"
check "checkout names the tracking ref" "remote-tracking ref: origin/master" "$out"
"$MYGIT" checkout master >/dev/null
out=$("$MYGIT" show origin/master 2>&1)
check "show accepts a tracking ref" "origin clash" "$out"
out=$("$MYGIT" blame trackme.txt origin/master 2>&1)
check "blame accepts a tracking ref" "track merge" "$out"

# the refusal names every accepted form
out=$("$MYGIT" merge no/such-ref 2>&1); rc=$?
expect_fail "merging an unknown ref refuses" "$rc"
check "the merge refusal lists every accepted form" \
    "not a branch, a tag, a remote-tracking ref or a commit" "$out"
out=$("$MYGIT" checkout no/such-ref 2>&1); rc=$?
expect_fail "checkout of an unknown ref refuses" "$rc"
check "the checkout refusal lists every accepted form" \
    "not a branch, a tag, a remote-tracking ref or a commit" "$out"

# help says the merge line takes any ref now
out=$("$MYGIT" help 2>&1)
check "help documents the merge ref forms" "merge <ref>" "$out"
check "help documents push" "push <remote>" "$out"
check "help documents fetch" "fetch" "$out"
check "help documents pull" "pull <remote>" "$out"
check "help documents remote add" "remote add" "$out"

# ---- paths with spaces (index format 2, since 1.17) ----------------------
# the index and the commit records used to split paths on whitespace, so
# a name like "my notes.txt" silently mis-parsed. Format 2 lists the hash
# first (a fixed 64-hex field) and the path last, spaces included; old
# files read with the last-token-is-hash rule and upgrade on the first
# write. The whole daily loop runs on such names here
rm -rf spaces-lab
mkdir spaces-lab
cd spaces-lab || exit 1

"$MYGIT" init >/dev/null
printf 'note one\n' > "my notes.txt"
mkdir "a dir"
printf 'deep content\n' > "a dir/inner file.txt"
out=$("$MYGIT" add "my notes.txt" "a dir/inner file.txt" 2>&1)
check "add stages a spaced file" "Staged file: my notes.txt" "$out"
check "add stages a spaced nested file" "Staged file: a dir/inner file.txt" "$out"
out=$("$MYGIT" commit -m "spaces work" 2>&1)
check "commit takes spaced paths" "spaces work" "$out"
out=$(head -1 .mygit/index)
check "the index opens with the format marker" "mygit-index 2" "$out"
out=$("$MYGIT" status 2>&1 | tail -1)
check "status is clean over spaced paths" "nothing to commit, working tree clean" "$out"

printf 'edited note\n' > "my notes.txt"
out=$("$MYGIT" diff 2>&1)
check "diff shows a spaced path" "diff -- my notes.txt" "$out"
"$MYGIT" add "my notes.txt" >/dev/null
out=$("$MYGIT" diff --staged 2>&1)
check "diff --staged shows a spaced path" "my notes.txt" "$out"
"$MYGIT" restore --staged "my notes.txt" >/dev/null
"$MYGIT" restore "my notes.txt" >/dev/null
out=$(cat "my notes.txt")
check "restore puts the committed content back" "note one" "$out"

# diverged branches whose edits ride on spaced paths
"$MYGIT" checkout -b rival >/dev/null
printf 'rival side\n' > "my notes.txt"
"$MYGIT" add "my notes.txt" >/dev/null
"$MYGIT" commit -m "rival edit" >/dev/null
"$MYGIT" checkout master >/dev/null
printf 'deep edit\n' > "a dir/inner file.txt"
"$MYGIT" add "a dir/inner file.txt" >/dev/null
"$MYGIT" commit -m "master edit" >/dev/null
out=$("$MYGIT" merge rival 2>&1)
check "merge auto-merges a spaced path" "Auto-merging my notes.txt" "$out"
check "the spaced file carries the rival edit" "rival side" "$(cat "my notes.txt")"
check "the nested spaced file keeps the master edit" "deep edit" "$(cat "a dir/inner file.txt")"

# the conflict flow names and resolves spaced paths
"$MYGIT" checkout -b clash >/dev/null
printf 'clash side\n' > "my notes.txt"
"$MYGIT" add "my notes.txt" >/dev/null
"$MYGIT" commit -m "clash edit" >/dev/null
"$MYGIT" checkout master >/dev/null
printf 'master side\n' > "my notes.txt"
"$MYGIT" add "my notes.txt" >/dev/null
"$MYGIT" commit -m "master clash" >/dev/null
out=$("$MYGIT" merge clash 2>&1); rc=$?
expect_fail "a spaced-path conflict exits nonzero" "$rc"
check "the conflict names the spaced path" \
    "CONFLICT (content): Merge conflict in my notes.txt" "$out"
out=$("$MYGIT" status 2>&1)
check "status lists the spaced unmerged path" "both modified: my notes.txt" "$out"
out=$(cat .mygit/conflicts)
check "the conflicts file keeps the spaced path intact" \
    "content my notes.txt" "$out"
printf 'resolved together\n' > "my notes.txt"
"$MYGIT" add "my notes.txt" >/dev/null
out=$("$MYGIT" commit -m "resolve spaced" 2>&1)
check "the resolution concludes the merge" "resolve spaced" "$out"
check "the file carries the resolution" "resolved together" "$(cat "my notes.txt")"

# stash parks and returns a spaced edit
printf 'wip note\n' > "my notes.txt"
out=$("$MYGIT" stash 2>&1)
check "stash parks a spaced edit" "Saved working directory" "$out"
out=$("$MYGIT" status 2>&1 | tail -1)
check "the tree is clean after stashing" "nothing to commit, working tree clean" "$out"
"$MYGIT" stash pop >/dev/null
out=$(cat "my notes.txt")
check "stash pop returns the spaced edit" "wip note" "$out"
"$MYGIT" restore "my notes.txt" >/dev/null

# grep and blame over spaced names
printf 'find me here\n' > "another file.txt"
"$MYGIT" add "another file.txt" >/dev/null
"$MYGIT" commit -m "another file" >/dev/null
out=$("$MYGIT" grep "find me" 2>&1)
check "grep reports a spaced path" "another file.txt:1:find me here" "$out"
out=$("$MYGIT" blame "another file.txt" 2>&1)
check "blame reads a spaced path" "find me here" "$out"

# cherry-pick and revert speak spaced paths
printf 'pick me\n' > "pick file.txt"
"$MYGIT" add "pick file.txt" >/dev/null
"$MYGIT" commit -m "pick target" >/dev/null
PICK=$("$MYGIT" log --oneline | head -1 | awk '{print $2}')
"$MYGIT" revert "$PICK" >/dev/null
out=$("$MYGIT" status 2>&1 | tail -1)
check "revert removes the spaced file again" "nothing to commit, working tree clean" "$out"
"$MYGIT" cherry-pick "$PICK" >/dev/null
out=$(cat "pick file.txt")
check "cherry-pick brings the spaced file back" "pick me" "$out"
out=$("$MYGIT" log --oneline | head -1)
check "the pick names its source commit" "cherry picked" "$out"

# clone into a name with spaces, then talk across repositories
cd .. || exit 1
out=$("$MYGIT" clone spaces-lab "clone dst with space" 2>&1)
check "clone into a spaced destination" "done." "$out"
out=$(cat "clone dst with space/my notes.txt")
check "the clone carries the spaced file" "resolved together" "$out"
out=$(cat "clone dst with space/pick file.txt")
check "the clone carries the picked file" "pick me" "$out"
cd "clone dst with space" || exit 1
printf 'remote edit\n' > "a dir/inner file.txt"
"$MYGIT" add "a dir/inner file.txt" >/dev/null
"$MYGIT" commit -m "remote side" >/dev/null
printf 'pushed from the clone\n' > "push me.txt"
"$MYGIT" add "push me.txt" >/dev/null
"$MYGIT" commit -m "push side" >/dev/null
cd ../spaces-lab || exit 1
"$MYGIT" remote add origin "../clone dst with space" >/dev/null
out=$("$MYGIT" pull origin master 2>&1)
check "pull moves a spaced path across repos" "Fast-forward" "$out"
out=$(cat "a dir/inner file.txt")
check "the pulled spaced file carries the remote edit" "remote edit" "$out"
printf 'local push\n' > "local push.txt"
"$MYGIT" add "local push.txt" >/dev/null
"$MYGIT" commit -m "local side" >/dev/null
out=$("$MYGIT" push origin master 2>&1)
check "push moves a spaced path out" "master -> master" "$out"
out=$(cat "../clone dst with space/local push.txt")
check "the pushed file lands in the remote checkout" "local push" "$out"
out=$(cd "../clone dst with space" && "$MYGIT" status 2>&1)
check "the remote checkout stays clean over spaced paths" \
    "working tree clean" "$out"

# a path that is itself hash-shaped: the reader must not mistake the file
# name for the object hash - object existence breaks the tie
HEX=0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef
printf 'hex content\n' > "$HEX"
out=$("$MYGIT" add "$HEX" 2>&1)
check "a hash-shaped path stages" "Staged file: $HEX" "$out"
"$MYGIT" commit -m "hex named" >/dev/null
out=$("$MYGIT" status 2>&1 | tail -1)
check "the hash-shaped path commits clean" "nothing to commit, working tree clean" "$out"
cd .. || exit 1
"$MYGIT" clone spaces-lab "hex clone" >/dev/null
out=$(cat "hex clone/$HEX")
check "a hash-shaped path survives the clone" "hex content" "$out"
cd "hex clone" || exit 1
"$MYGIT" checkout -b hexfeather >/dev/null
printf 'hex edited\n' > "$HEX"
"$MYGIT" add "$HEX" >/dev/null
"$MYGIT" commit -m "hex edit" >/dev/null
"$MYGIT" checkout master >/dev/null
out=$(cat "$HEX")
check "the hash-shaped path round-trips checkout" "hex content" "$out"
cd .. || exit 1

# ---- the format 1 migration ----------------------------------------------
# a repository last touched by a pre-1.17 binary: path-first index, no
# marker. It reads with the old rule and upgrades on the first write
rm -rf migrate-lab
mkdir migrate-lab
cd migrate-lab || exit 1
"$MYGIT" init >/dev/null
printf 'v1 content\n' > old.txt
printf 'v1 spaced\n' > "spaced file.txt"
"$MYGIT" add old.txt "spaced file.txt" >/dev/null
"$MYGIT" commit -m "v1 base" >/dev/null
h_old=$(grep ' old.txt$' .mygit/index | cut -d' ' -f1)
h_sp=$(grep ' spaced file.txt$' .mygit/index | cut -d' ' -f1)
printf 'old.txt %s\nspaced file.txt %s\n' "$h_old" "$h_sp" > .mygit/index
out=$("$MYGIT" status 2>&1 | tail -1)
check "a format 1 index still reads, spaced path included" \
    "nothing to commit, working tree clean" "$out"
printf 'v1 edited\n' > old.txt
"$MYGIT" add old.txt >/dev/null
out=$(head -1 .mygit/index)
check "the first staging write upgrades the index" "mygit-index 2" "$out"
out=$("$MYGIT" commit -m "migrated" 2>&1)
check "the migrated index commits" "migrated" "$out"
out=$(cat "spaced file.txt")
check "the spaced file survives the migration" "v1 spaced" "$out"

# a commit record left by a pre-1.17 binary: path-first pair lines
alien_id=$(printf 'spaced-alien' | sha256_stdin)
alien_obj=$(printf 'alien spaced content\n' | sha256_stdin)
printf 'alien spaced content\n' > ".mygit/objects/$alien_obj"
printf '\n2026-01-01T00:00:00.000000\nold spaced history\n--FILES--\nold spaced note.txt %s\n' \
    "$alien_obj" > ".mygit/commits/$alien_id"
"$MYGIT" checkout "$alien_id" >/dev/null
out=$(cat "old spaced note.txt")
check "a format 1 commit record reads, spaced path included" \
    "alien spaced content" "$out"
out=$("$MYGIT" log --oneline 2>&1 | head -1)
check "the old-format commit shows in the log" "old spaced history" "$out"
"$MYGIT" checkout master >/dev/null

# line breaks never fit the line-based formats, so add refuses them up
# front - a walk and a named file both say no
if [[ "$windows" -eq 0 ]]; then
    printf 'x' > $'br\neak.txt'
    out=$("$MYGIT" add . 2>&1); rc=$?
    expect_fail "the directory walk refuses a line-break path" "$rc"
    check "the walk refusal explains itself" \
        "paths with line breaks cannot be tracked" "$out"
    out=$("$MYGIT" add $'br\neak.txt' 2>&1); rc=$?
    expect_fail "a named line-break path refuses" "$rc"
    check "the refusal explains itself" \
        "paths with line breaks cannot be tracked" "$out"
    rm -f $'br\neak.txt'
fi

cd .. || exit 1

# ---- diff across refs and log limits (since 1.18) -------------------------
# one repository, three snapshots: base -> a feature branch that adds a
# file, master adds another. Every diff mode compares its own pair of
# snapshots, and log starts wherever a ref names - with -n capping the walk
rm -rf review-lab
mkdir review-lab
cd review-lab || exit 1
"$MYGIT" init >/dev/null
printf 'base line\n' > shared.txt
"$MYGIT" add shared.txt >/dev/null
"$MYGIT" commit -m "base commit" >/dev/null
base_id=$("$MYGIT" log --oneline | head -1 | awk '{print $2}')
"$MYGIT" checkout -b feature >/dev/null
printf 'feature line\n' > feature.txt
"$MYGIT" add feature.txt >/dev/null
"$MYGIT" commit -m "feature commit" >/dev/null
feature_id=$("$MYGIT" log --oneline | head -1 | awk '{print $2}')
"$MYGIT" checkout master >/dev/null
printf 'master line\n' > master.txt
"$MYGIT" add master.txt >/dev/null
"$MYGIT" commit -m "master commit" >/dev/null

out=$("$MYGIT" diff master feature)
check "the two-ref diff names both snapshots" \
    "diff between 'master' (" "$out"
check "the two-ref diff names the second snapshot too" "'feature' (" "$out"
check "the two-ref diff shows the feature file as added" \
    "feature.txt (new file)" "$out"
check "the two-ref diff shows the feature content" "+feature line" "$out"
check "the two-ref diff shows the master file as missing there" \
    "master.txt (deleted)" "$out"
out=$("$MYGIT" diff feature master)
check "the reversed two-ref diff flips the file sides" \
    "master.txt (new file)" "$out"
out=$("$MYGIT" diff master master | tail -n +2)
check_empty "two identical snapshots produce no file blocks" "$out"
out=$("$MYGIT" diff "${base_id:0:7}" feature)
check "a commit id prefix works as a diff side" "feature.txt (new file)" "$out"
"$MYGIT" tag v-base "$base_id" >/dev/null
out=$("$MYGIT" diff v-base feature)
check "a tag works as a diff side" "feature.txt (new file)" "$out"

out=$("$MYGIT" diff master nope 2>&1); rc=$?
expect_fail "a bad diff ref refuses" "$rc"
check "the diff refusal names the revision" "fatal: bad revision 'nope'" "$out"
out=$("$MYGIT" diff master feature master 2>&1); rc=$?
expect_fail "a third diff ref refuses" "$rc"
check "the three-ref refusal explains itself" "at most two refs" "$out"
out=$("$MYGIT" diff --staged master feature 2>&1); rc=$?
expect_fail "'--staged' with two refs refuses" "$rc"
check "the --staged refusal explains itself" "at most one ref" "$out"

# one-ref diffs: the named snapshot against the working tree (or the index)
printf 'base line\nedited locally\n' > shared.txt
out=$("$MYGIT" diff master)
check "a one-ref diff reaches the working tree" "+edited locally" "$out"
check "the one-ref diff names the snapshot and side" \
    "and the working tree" "$out"
"$MYGIT" add shared.txt >/dev/null
out=$("$MYGIT" diff --staged master)
check "a one-ref staged diff reaches the index" "+edited locally" "$out"
check "the staged one-ref diff names the index" "and the index" "$out"
"$MYGIT" commit -m "shared edit" >/dev/null
out=$("$MYGIT" diff master | tail -n +2)
check_empty "the one-ref diff quiets once everything matches" "$out"
rm shared.txt
out=$("$MYGIT" diff master)
check "a deletion on disk shows in the one-ref diff" "shared.txt (deleted)" "$out"
"$MYGIT" restore shared.txt >/dev/null

# log limits and starting refs
out=$("$MYGIT" log --oneline -n 1)
check "log -n 1 shows the newest commit" "shared edit" "$out"
if [[ $(echo "$out" | wc -l) -eq 1 ]]; then
    pass=$((pass + 1))
else
    fail=$((fail + 1))
    echo "FAIL: log -n 1 prints exactly one line"
fi
out=$("$MYGIT" log --oneline -n 2 feature)
if [[ $(echo "$out" | wc -l) -eq 2 ]]; then
    pass=$((pass + 1))
else
    fail=$((fail + 1))
    echo "FAIL: log -n 2 prints exactly two lines"
fi
check "the feature walk leads with the feature tip" "$feature_id" "$out"
check "the feature walk reaches through to the base" "base commit" "$out"
out=$("$MYGIT" log -n 1)
if [[ $(echo "$out" | grep -c '^Commit:') -eq 1 ]]; then
    pass=$((pass + 1))
else
    fail=$((fail + 1))
    echo "FAIL: full log -n 1 prints one commit block"
fi
out=$("$MYGIT" log --oneline "$base_id")
if [[ $(echo "$out" | wc -l) -eq 1 ]]; then
    pass=$((pass + 1))
else
    fail=$((fail + 1))
    echo "FAIL: log from the base commit sees only the base"
fi
check "the base walk shows the base message" "base commit" "$out"
out=$("$MYGIT" log --oneline feature)
check "a branch name starts the log walk" "feature commit" "$out"
check "the log walk from a branch passes the base too" "base commit" "$out"
out=$("$MYGIT" log nope 2>&1); rc=$?
expect_fail "a bad log revision refuses" "$rc"
check "the log refusal names the revision" "fatal: bad revision 'nope'" "$out"
out=$("$MYGIT" log master feature 2>&1); rc=$?
expect_fail "a second log ref refuses" "$rc"
check "the two-ref log refusal explains itself" \
    "at most one starting ref" "$out"
out=$("$MYGIT" log -n 2>&1); rc=$?
expect_fail "'-n' without a number refuses" "$rc"
out=$("$MYGIT" log -n 0 2>&1); rc=$?
expect_fail "'-n 0' refuses" "$rc"
out=$("$MYGIT" log -n abc 2>&1); rc=$?
expect_fail "'-n abc' refuses" "$rc"
check "the -n refusal names the bad count" "needs a positive number" "$out"

cd .. || exit 1

# A local transfer must not advertise a history it could not finish copying.
mkdir -p transfer-failure/sender transfer-failure/receiver
cd transfer-failure/receiver || exit 1
"$MYGIT" init >/dev/null
cd ../sender || exit 1
"$MYGIT" init >/dev/null
printf 'first snapshot\n' > notes
"$MYGIT" add notes >/dev/null
"$MYGIT" commit -m base >/dev/null
"$MYGIT" remote add backup ../receiver
"$MYGIT" push backup >/dev/null
old_tip=$(cat .mygit/refs/heads/master)
printf 'next snapshot\n' > notes
blob=$(sha256_stdin < notes)
"$MYGIT" add notes >/dev/null
"$MYGIT" commit -m next >/dev/null
new_tip=$(cat .mygit/refs/heads/master)
mv ".mygit/objects/$blob" saved-blob
"$MYGIT" push backup >/dev/null 2>&1; rc=$?
expect_fail "incomplete push returns failure" "$rc"
check "incomplete push preserves destination tip" "$old_tip" "$(cat ../receiver/.mygit/refs/heads/master)"
check "incomplete push preserves destination file" "first snapshot" "$(cat ../receiver/notes)"
check_missing "incomplete push does not publish an incomplete record" "../receiver/.mygit/commits/$new_tip"
printf 'damaged bytes' > ".mygit/objects/$blob"
"$MYGIT" push backup >/dev/null 2>&1; rc=$?
expect_fail "push rejects a blob with a checksum mismatch" "$rc"
mv saved-blob ".mygit/objects/$blob"
"$MYGIT" push backup >/dev/null 2>&1; rc=$?
expect_ok "push retries successfully after repairing source" "$rc"
check "successful retry materializes repaired object" "next snapshot" "$(cat ../receiver/notes)"
cd ../.. || exit 1

# Final-file deletion is a real snapshot, and checkout must not overwrite
# the untracked work someone creates at the same path later.
mkdir checkout-protection && cd checkout-protection || exit 1
"$MYGIT" init >/dev/null
printf 'tracked\n' > note
"$MYGIT" add note >/dev/null
"$MYGIT" commit -m base >/dev/null
"$MYGIT" branch saved >/dev/null
"$MYGIT" rm note >/dev/null
"$MYGIT" commit -m empty >/dev/null; rc=$?
expect_ok "commit can record deletion of the last tracked file" "$rc"
printf 'untracked draft\n' > note
"$MYGIT" checkout saved >/dev/null 2>&1; rc=$?
expect_fail "checkout refuses a conflicting untracked file" "$rc"
check "untracked bytes survive checkout refusal" "untracked draft" "$(cat note)"
check "checkout refusal leaves HEAD attached" "refs/heads/master" "$(cat .mygit/HEAD)"
rm note
"$MYGIT" checkout saved >/dev/null; rc=$?
expect_ok "checkout succeeds after moving the obstruction" "$rc"
blob=$(sha256_stdin < note)
printf 'in-progress edit\n' > note
mv ".mygit/objects/$blob" saved-blob
"$MYGIT" restore note >/dev/null 2>&1; rc=$?
expect_fail "restore refuses a missing object" "$rc"
check "missing-object refusal preserves the working copy" "in-progress edit" "$(cat note)"
cd .. || exit 1

# Exercise both SHA entry points across padding, block and stream boundaries.
mkdir verification && cd verification || exit 1
"$MYGIT" init >/dev/null
out=$("$MYGIT" verify-store 2>&1); rc=$?
expect_ok "empty store verifies" "$rc"
check "empty inventory reported" "Verified 0 object(s) and 0 commit(s)" "$out"
for size in 0 1 55 56 63 64 65 119 120 8191 8192 8193; do
    dd if=/dev/zero of="blob-$size" bs=1 count="$size" 2>/dev/null
    expected=$(sha256_stdin < "blob-$size")
    "$MYGIT" add "blob-$size" >/dev/null
    check_file "hash matches external SHA-256 at length $size" ".mygit/objects/$expected"
done
"$MYGIT" commit -m base >/dev/null
parent=$(cat .mygit/refs/heads/master)
printf 'second snapshot' > text
"$MYGIT" add text >/dev/null
"$MYGIT" commit -m next >/dev/null
out=$("$MYGIT" verify-store 2>&1); rc=$?
expect_ok "complete history and streamed hashes verify" "$rc"
check "reports the complete inventory" "Verified 13 object(s) and 2 commit(s)" "$out"
blob=$(sha256_stdin < text)
mv ".mygit/objects/$blob" original
"$MYGIT" verify-store >/dev/null 2>&1; rc=$?
expect_fail "verification detects a missing referenced blob" "$rc"
printf 'different bytes' > ".mygit/objects/$blob"
"$MYGIT" verify-store >/dev/null 2>&1; rc=$?
expect_fail "verification detects changed object bytes" "$rc"
mv original ".mygit/objects/$blob"
mv ".mygit/commits/$parent" original
"$MYGIT" verify-store >/dev/null 2>&1; rc=$?
expect_fail "verification detects a missing parent" "$rc"
mv original ".mygit/commits/$parent"
sed 's/^base$/edited/' ".mygit/commits/$parent" > changed
mv changed ".mygit/commits/$parent"
"$MYGIT" verify-store >/dev/null 2>&1; rc=$?
expect_fail "verification detects a changed commit message" "$rc"
cd .. || exit 1

# A clone copies history, not private preferences. Malformed metadata must
# never be partially parsed and rewritten during a subsequent add.
mkdir store-formats && cd store-formats || exit 1
"$MYGIT" init >/dev/null
printf 'contents' > 'file with spaces'
"$MYGIT" add 'file with spaces' >/dev/null
"$MYGIT" commit -m base >/dev/null
# Older Windows builds wrote text-mode metadata; it must remain readable
# when a store is copied to a machine with LF-native streams.
tip=$(cat .mygit/refs/heads/master)
for record in .mygit/index ".mygit/commits/$tip"; do
    awk '{sub(/\r$/, ""); printf "%s\r\n", $0}' "$record" > crlf
    mv crlf "$record"
done
"$MYGIT" verify-store >/dev/null 2>&1; rc=$?
expect_ok "CRLF commit records retain the same verified identity" "$rc"
out=$("$MYGIT" status 2>&1); rc=$?
expect_ok "CRLF index is readable" "$rc"
check "CRLF index matches its commit" "working tree clean" "$out"
printf 'local only' > .mygit/preferences
"$MYGIT" clone . copy >/dev/null; rc=$?
expect_ok "allowlisted clone succeeds" "$rc"
check_missing "clone does not import local preferences" copy/.mygit/preferences
check "clone materializes committed bytes" "contents" "$(cat 'copy/file with spaces')"
printf 'mygit-index 2\ntruncated row\n' > .mygit/index
cp .mygit/index before-index
"$MYGIT" add 'file with spaces' >/dev/null 2>&1; rc=$?
expect_fail "staging refuses a malformed existing index" "$rc"
cmp before-index .mygit/index; rc=$?
expect_ok "malformed index is preserved for recovery" "$rc"
cd .. || exit 1

echo
echo "passed: $pass, failed: $fail"
[[ $fail -eq 0 ]]
