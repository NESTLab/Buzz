#!/usr/bin/env python3
"""Compiles every script with the old compiler and with bzzc, runs both on the
same VM, and compares what they print.

  compare_compilers.py --build BUILD_DIR [--commit 6f2f38e] [-v] [scripts...]

The old compiler is rebuilt from the sources of --commit (git show), linked to
the libbuzz of BUILD_DIR. Without scripts, all the scripts of the repository
are compared. A difference is fine only if expected.txt lists the script, with
the entry of section 4.1 of the rewrite plan that explains it. A script that only
the new compiler compiles uses the additions of section 4.2, which were syntax
errors: it is not a difference.

Positions in runtime errors are compared apart: the old compiler often pointed
to the next token, so they are expected to differ. They are listed with -v.
"""

import argparse
import glob
import os
import re
import shlex
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.normpath(os.path.join(HERE, "..", ".."))
REPO = os.path.normpath(os.path.join(SRC, ".."))
OLD_SOURCES = ["buzzlex.h", "buzzlex.c", "buzzparser.h", "buzzparser.c", "buzzparse.c"]


def build_old_compiler(commit, build, tmp):
    """Returns the path of the old bzzparse."""
    root = os.path.join(tmp, "old")
    d = os.path.join(root, "buzz")
    os.makedirs(d)
    for f in OLD_SOURCES:
        text = subprocess.run(["git", "-C", REPO, "show", f"{commit}:src/buzz/{f}"],
                              check=True, stdout=subprocess.PIPE).stdout
        with open(os.path.join(d, f), "wb") as out:
            out.write(text)
    exe = os.path.join(d, "bzzparse")
    libdir = os.path.join(build, "buzz")
    subprocess.run(["cc", "-std=c99", "-D_GNU_SOURCE", "-w", "-g",
                    "-I", root, "-I", SRC, "-I", build,
                    os.path.join(d, "buzzlex.c"), os.path.join(d, "buzzparser.c"),
                    os.path.join(d, "buzzparse.c"),
                    "-L", libdir, "-lbuzz", f"-Wl,-rpath,{libdir}", "-lm", "-o", exe],
                   check=True)
    return exe


def all_scripts():
    out = subprocess.run(["git", "-C", REPO, "ls-files", "*.bzz"], check=True,
                         stdout=subprocess.PIPE).stdout.decode().split()
    return [os.path.join(REPO, f) for f in out]


def sim_options(script):
    """The bzzsim options of a test, or a few steps for other scripts."""
    for line in open(script, errors="replace"):
        if line.startswith("#@ sim"):
            return shlex.split(line[6:])
    return ["-n", "3", "-s", "5"]


def bzzc_options(script):
    """The bzzc options of a test (#@ bzzc), such as --std=1."""
    for line in open(script, errors="replace"):
        if line.startswith("#@ bzzc"):
            return shlex.split(line[7:])
    return []


def run(cmd, env, timeout=60):
    try:
        p = subprocess.run(cmd, env=env, timeout=timeout, stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT)
        return p.returncode, p.stdout.decode("utf-8", "replace")
    except subprocess.TimeoutExpired:
        return "timeout", ""


def clean(text):
    """Removes directories; splits positions of runtime errors from the rest."""
    lines, positions = [], []
    for line in text.splitlines():
        line = re.sub(r"(?:/[^/\s:'\"]+)+/([^/\s:'\"]+)", r"\1", line).rstrip()
        m = re.match(r"^(.*ERROR) (\S+:\d+:\d+): ?(.*)$", line)
        if m:
            positions.append(m.group(2))
            line = f"{m.group(1)} <position> {m.group(3)}"
        lines.append(line)
    return lines, positions


def compile_and_run(script, compile_cmds, bzzsim, env, base):
    """Returns ('compile error' | 'ok', output lines, error positions)."""
    for cmd in compile_cmds:
        status, out = run(cmd, env)
        if status != 0:
            return "compile error", [], []
    status, out = run([bzzsim] + sim_options(script) + [base + ".bo", base + ".bdb"], env)
    lines, positions = clean(out)
    if status == "timeout":
        lines.append("<timeout>")
    elif status < 0:
        # Memory bugs of the VM: the C library's message depends on the heap layout
        lines = [l for l in lines if not re.search(r"free\(|malloc|corruption", l)]
        lines.append("<crash>")
    elif status != 0:
        lines.append(f"<exit status {status}>")
    return "ok", lines, positions


def load_expected():
    expected = {}
    for line in open(os.path.join(HERE, "expected.txt")):
        line = line.strip()
        if line and not line.startswith("#"):
            script, _, why = line.partition(" ")
            expected[script] = why.strip()
    return expected


def main():
    p = argparse.ArgumentParser(description=__doc__,
                                formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--build", required=True)
    p.add_argument("--commit", default="6f2f38e")
    p.add_argument("-v", "--verbose", action="store_true")
    p.add_argument("scripts", nargs="*")
    args = p.parse_args()
    build = os.path.abspath(args.build)
    bzzc = os.path.join(build, "buzz", "bzzc")
    bzzasm = os.path.join(build, "buzz", "bzzasm")
    bzzsim = os.path.join(build, "testing", "bzzsim")
    expected = load_expected()
    scripts = [os.path.abspath(s) for s in args.scripts] or all_scripts()
    unexpected = 0
    with tempfile.TemporaryDirectory(prefix="buzzcmp") as tmp:
        old_bzzparse = build_old_compiler(args.commit, build, tmp)
        for script in sorted(scripts):
            rel = os.path.relpath(script, SRC)
            options = bzzc_options(script)
            if "--migrate" in options:
                # It only lists messages, and makes no bytecode
                if args.verbose:
                    print(f"{rel}: skipped (--migrate)")
                continue
            here = os.path.dirname(script)
            env = dict(os.environ)
            env["BUZZ_INCLUDE_PATH"] = ":".join(
                [here, os.path.join(here, "lib"), SRC, os.path.join(SRC, "include")])
            env.setdefault("ASAN_OPTIONS", "detect_leaks=0")
            old, new = os.path.join(tmp, "old_out"), os.path.join(tmp, "new_out")
            r_old = compile_and_run(script, [[old_bzzparse, script, old + ".basm"],
                                             [bzzasm, old + ".basm", old + ".bo", old + ".bdb"]],
                                    bzzsim, env, old)
            r_new = compile_and_run(script, [[bzzc] + options +
                                             ["-b", new + ".bo", "-d", new + ".bdb", script]],
                                    bzzsim, env, new)
            same = r_old[:2] == r_new[:2]
            why = expected.get(rel)
            if r_old[0] == "compile error" and r_new[0] == "ok" and not why:
                if args.verbose:
                    print(f"{rel}: uses syntax added by section 4.2")
            elif same and why:
                print(f"{rel}: listed in expected.txt, but there is no difference")
                unexpected += 1
            elif not same and why:
                print(f"{rel}: differs as expected ({why})")
            elif not same:
                unexpected += 1
                print(f"{rel}: UNEXPECTED DIFFERENCE")
                print(f"    old: {r_old[0]}")
                print("\n".join("      " + l for l in r_old[1][:15]))
                print(f"    new: {r_new[0]}")
                print("\n".join("      " + l for l in r_new[1][:15]))
            elif args.verbose:
                print(f"{rel}: same")
            if same and r_old[2] != r_new[2] and args.verbose:
                print(f"    error position: old {' '.join(r_old[2])}, new {' '.join(r_new[2])}")
    print(f"{len(scripts)} scripts, {unexpected} unexpected differences")
    return 1 if unexpected else 0


if __name__ == "__main__":
    sys.exit(main())
