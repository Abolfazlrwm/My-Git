#!/usr/bin/env python3
"""Reproducible performance numbers for mygit.

Builds a synthetic source tree, runs the everyday operations several times
against a fresh repository each run, and reports medians in milliseconds.
If the system has git installed, the same workload runs against it for
reference — same machine, same tree, same shell semantics.

Usage: python3 scripts/benchmark.py [path-to-mygit] [files] [runs]

Defaults: ./mygit 300 files 5 runs. The generated tree is deterministic
(same bytes on every machine), so numbers are comparable across runs.
"""

import os
import platform
import statistics
import subprocess
import sys
import tempfile
import time
import shutil

NFILES_DEFAULT = 300
NRUNS_DEFAULT = 5
LINES_PER_FILE = 60
DIRTY_COUNT = 10


def gen_tree(root, nfiles):
    """Deterministic tree: src/modNN/fileXXX.cpp, ~1.6 KB each."""
    total = 0
    for i in range(nfiles):
        sub = os.path.join(root, "src", "mod%02d" % (i // 25))
        os.makedirs(sub, exist_ok=True)
        path = os.path.join(sub, "file%03d.cpp" % i)
        with open(path, "w") as f:
            f.write("// module %d: generated benchmark file\n" % i)
            for j in range(LINES_PER_FILE):
                f.write("int sym_%d_%d = %d * %d + %d;\n" % (i, j, i, j, i % 7))
        total += os.path.getsize(path)
    return total


def all_files(root):
    """Working-tree files only: anything under a dot directory (.git,
    .mygit) is repository metadata, not content, and both tools agree."""
    out = []
    for dirpath, dirnames, filenames in os.walk(root):
        dirnames[:] = [d for d in dirnames if not d.startswith(".")]
        for name in filenames:
            if not name.startswith("."):
                out.append(os.path.relpath(os.path.join(dirpath, name), root))
    return sorted(out)


def touch_dirty(root, count):
    """Append a line to the first `count` files (alphabetical order)."""
    for path in all_files(root)[:count]:
        with open(os.path.join(root, path), "a") as f:
            f.write("// dirty edit for benchmark\n")


class Repo:
    """A throwaway repository for one tool, one scenario, one run."""

    def __init__(self, tool, binary, nfiles):
        self.tool = tool
        self.binary = binary
        self.dir = tempfile.mkdtemp(prefix="mygit-bench-")
        self.tree_bytes = gen_tree(self.dir, nfiles)
        self.nfiles = nfiles
        if tool == "git":
            self.cfg = ("-c", "init.defaultBranch=master",
                        "-c", "user.email=bench@invalid",
                        "-c", "user.name=bench")
        else:
            self.cfg = ()

    def run(self, *args):
        return subprocess.run([self.binary, *args], cwd=self.dir,
                              stdout=subprocess.DEVNULL,
                              stderr=subprocess.DEVNULL, check=True)

    def setup(self):
        """init + first add + first commit, so later scenarios have a base."""
        if self.tool == "mygit":
            self.run("init")
            self.run("add", *all_files(self.dir))
            self.run("commit", "-m", "initial import")
        else:
            subprocess.run([self.binary, *self.cfg, "init"], cwd=self.dir,
                           stdout=subprocess.DEVNULL,
                           stderr=subprocess.DEVNULL, check=True)
            subprocess.run([self.binary, *self.cfg, "add", "-A"], cwd=self.dir,
                           stdout=subprocess.DEVNULL,
                           stderr=subprocess.DEVNULL, check=True)
            subprocess.run([self.binary, *self.cfg, "commit", "-m", "initial import"],
                           cwd=self.dir, stdout=subprocess.DEVNULL,
                           stderr=subprocess.DEVNULL, check=True)

    def git_run(self, *args):
        subprocess.run([self.binary, *self.cfg, *args], cwd=self.dir,
                       stdout=subprocess.DEVNULL,
                       stderr=subprocess.DEVNULL, check=True)

    def destroy(self):
        shutil.rmtree(self.dir, ignore_errors=True)


def bench_scenario(tool, binary, nfiles, runs, setup_kind, scenario):
    """Times `scenario(repo)` over `runs` fresh repositories. Returns ms list."""
    samples = []
    for _ in range(runs):
        repo = Repo(tool, binary, nfiles)
        try:
            if setup_kind == "empty":
                pass
            elif setup_kind == "init-only":
                if tool == "mygit":
                    repo.run("init")
                else:
                    repo.git_run("init")
            elif setup_kind == "staged":
                if tool == "mygit":
                    repo.run("init")
                    repo.run("add", *all_files(repo.dir))
                else:
                    repo.git_run("init")
                    repo.git_run("add", "-A")
            elif setup_kind == "committed":
                repo.setup()
            else:
                raise ValueError(setup_kind)

            if scenario == "init":
                # needs an empty directory per sample
                repo.destroy()
                repo.dir = tempfile.mkdtemp(prefix="mygit-bench-")
                cmd = [repo.binary, *repo.cfg, "init"]
                t0 = time.perf_counter()
                subprocess.run(cmd, cwd=repo.dir, stdout=subprocess.DEVNULL,
                               stderr=subprocess.DEVNULL, check=True)
                samples.append((time.perf_counter() - t0) * 1000)
                continue

            if scenario == "add-first":
                # the repo was set up with init only; stage the whole tree
                if tool == "mygit":
                    cmd = lambda: repo.run("add", *all_files(repo.dir))
                else:
                    cmd = lambda: repo.git_run("add", "-A")
            elif scenario == "commit":
                cmd = (lambda: repo.run("commit", "-m", "snapshot")) if tool == "mygit" \
                    else (lambda: repo.git_run("commit", "-m", "snapshot"))
            elif scenario == "re-add-unchanged":
                cmd = (lambda: repo.run("add", *all_files(repo.dir))) if tool == "mygit" \
                    else (lambda: repo.git_run("add", "-A"))
            elif scenario == "status-clean":
                cmd = (lambda: repo.run("status")) if tool == "mygit" \
                    else (lambda: repo.git_run("status"))
            elif scenario in ("status-dirty", "diff-dirty"):
                touch_dirty(repo.dir, DIRTY_COUNT)
                if scenario == "status-dirty":
                    cmd = (lambda: repo.run("status")) if tool == "mygit" \
                        else (lambda: repo.git_run("status"))
                else:
                    cmd = (lambda: repo.run("diff")) if tool == "mygit" \
                        else (lambda: repo.git_run("diff"))
            elif scenario == "log":
                cmd = (lambda: repo.run("log", "--oneline")) if tool == "mygit" \
                    else (lambda: repo.git_run("log", "--oneline"))
            elif scenario == "checkout-switch":
                if tool == "mygit":
                    repo.run("branch", "other")
                    cmd = lambda: repo.run("checkout", "other")
                else:
                    repo.git_run("branch", "other")
                    cmd = lambda: repo.git_run("checkout", "other")
            else:
                raise ValueError(scenario)

            t0 = time.perf_counter()
            cmd()
            samples.append((time.perf_counter() - t0) * 1000)
        finally:
            repo.destroy()
    return samples


SCENARIOS = [
    ("init", "empty", "init"),
    ("add-first", "init-only", "add-first"),
    ("commit", "staged", "commit"),
    ("re-add-unchanged", "committed", "re-add-unchanged"),
    ("status-clean", "committed", "status-clean"),
    ("status-dirty", "committed", "status-dirty"),
    ("diff-dirty", "committed", "diff-dirty"),
    ("log", "committed", "log"),
    ("checkout-switch", "committed", "checkout-switch"),
]


def main():
    binary = sys.argv[1] if len(sys.argv) > 1 else "./mygit"
    nfiles = int(sys.argv[2]) if len(sys.argv) > 2 else NFILES_DEFAULT
    runs = int(sys.argv[3]) if len(sys.argv) > 3 else NRUNS_DEFAULT
    binary = os.path.abspath(binary)
    if not os.access(binary, os.X_OK):
        sys.exit("benchmark: %s is not executable" % binary)

    version = subprocess.run([binary, "version"], capture_output=True,
                             text=True).stdout.strip()

    print("# mygit benchmark")
    probe = tempfile.mkdtemp(prefix="mygit-bench-probe-")
    tree_bytes = gen_tree(probe, nfiles)
    shutil.rmtree(probe, ignore_errors=True)
    print("# generated tree: %d files, %d lines each, %.1f KB total"
          % (nfiles, LINES_PER_FILE, tree_bytes / 1024))
    print("# runs per scenario: %d (fresh repository every run, median reported)" % runs)
    print("# environment: %s, %d cores, %s" % (
        platform.platform(), os.cpu_count() or 0, cpu_model()))
    print("# %s" % version)
    sys_git = shutil.which("git")
    if sys_git:
        gv = subprocess.run(["git", "--version"], capture_output=True,
                            text=True).stdout.strip()
        print("# reference on the same machine: %s" % gv)
    print()
    header = "%-6s %-22s %10s %10s %10s" % ("tool", "scenario", "median", "min", "max")
    print(header + "  (ms)")
    print("-" * len(header))

    have_git = bool(sys_git)
    for name, setup_kind, scenario in SCENARIOS:
        row = []
        for tool in (["mygit"] + (["git"] if have_git else [])):
            exe = binary if tool == "mygit" else sys_git
            try:
                samples = bench_scenario(tool, exe, nfiles, runs,
                                         setup_kind, scenario)
                row.append("%-6s %-22s %10.1f %10.1f %10.1f" % (
                    tool, name, statistics.median(samples),
                    min(samples), max(samples)))
            except subprocess.CalledProcessError as e:
                row.append("%-6s %-22s %10s" % (tool, name, "FAILED"))
                print("%s  (scenario failed: %s)" % (row[-1], e), file=sys.stderr)
        for r in row:
            print(r)
    print()
    print("Note: mygit re-hashes every file on every `add` (no stat cache), so")
    print("`re-add-unchanged` is its most expensive routine. git's index keeps")
    print("per-file stat metadata and skips unchanged files. Both tools create")
    print("the same tree and run under the same shell on the same machine.")


def cpu_model():
    try:
        with open("/proc/cpuinfo") as f:
            for line in f:
                if line.startswith("model name"):
                    return line.split(":", 1)[1].strip()
    except OSError:
        pass
    return platform.processor() or "unknown cpu"


if __name__ == "__main__":
    main()
