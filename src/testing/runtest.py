#!/usr/bin/env python3
"""Compiles and runs one Buzz test script, and checks its output.

A test is a .bzz file that says in comments how to run it and what to expect:

  #@ sim -n 49 -s 200 -l 0.3   options for bzzsim (default: -n 1 -s 0)
  #@ count                     ignore who printed what: compare "<count>x <line>",
                               sorted
  #@ compile-error             the script must not compile; the expected output
                               is the errors of the compiler, without the lines
                               of the script it quotes under each message
  #@ compile-only              the script must compile; the expected output is
                               the warnings and notes of the compiler; it does
                               not run
  #@ warnings                  the expected output starts with the warnings and
                               notes of the compiler (and, with compile-error,
                               they are compared too). Without it, a warning
                               fails the test
  #@ bzzc OPTIONS              more options for bzzc, such as --std=1; with
                               --robot, the default robot is not given
  #@ timeout 60                seconds before giving up (default 20); sanitizer
                               builds get 10 times as much
  #@ xfail M3 reason           a known bug: the test must fail until milestone M3
                               fixes it. If it passes, remove this line.
  #@ xfail-sanitized M3 reason same, but the bug only shows in sanitizer builds
  #@ xfail-release M3 reason   same, but the bug only shows in normal builds
  #> text                      one line of expected output
  #> /regex/                   same, as a regular expression

Names of directories are removed from the output, and so is the robot id when
there is only one robot.

With --bzzparse and --bzzasm, the script is also compiled with them, and the
files they produce must be the same as those of bzzc. Not with #@ bzzc.

With --robot, scripts are compiled with that robot description (bzzsim.bzi).
"""

import argparse
import filecmp
import os
import re
import shlex
import subprocess
import sys
import tempfile


def parse(path):
    test = {"sim": ["-n", "1", "-s", "0"], "count": False, "compile_error": False,
            "compile_only": False, "warnings": False, "bzzc": [],
            "timeout": 20.0, "xfail": None, "expected": []}
    marks = {}
    with open(path) as f:
        for line in f:
            if line.startswith("#>"):
                test["expected"].append(line[2:].strip())
            elif line.startswith("#@"):
                word, _, rest = line[2:].strip().partition(" ")
                if word == "sim":
                    test["sim"] = shlex.split(rest)
                elif word == "count":
                    test["count"] = True
                elif word == "compile-error":
                    test["compile_error"] = True
                elif word == "compile-only":
                    test["compile_only"] = True
                elif word == "warnings":
                    test["warnings"] = True
                elif word == "bzzc":
                    test["bzzc"] += shlex.split(rest)
                elif word == "timeout":
                    test["timeout"] = float(rest)
                elif word in ("xfail", "xfail-sanitized", "xfail-release"):
                    marks[word] = rest
                else:
                    sys.exit(f"{path}: unknown directive '{word}'")
    return test, marks


def run(cmd, env, timeout):
    """Returns (exit status, output); the status is 'timeout' if it hangs."""
    try:
        p = subprocess.run(cmd, env=env, timeout=timeout, stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT)
        return p.returncode, p.stdout.decode("utf-8", "replace")
    except subprocess.TimeoutExpired as e:
        return "timeout", (e.stdout or b"").decode("utf-8", "replace")


def clean(text, single):
    lines = []
    for line in text.splitlines():
        line = re.sub(r"(?:/[^/\s:'\"]+)+/([^/\s:'\"]+)", r"\1", line).rstrip()
        if single:
            line = re.sub(r"^\[0\] ?", "", line)
        if line:
            lines.append(line)
    return lines


def matches(expected, actual):
    if len(expected) != len(actual):
        return False
    for e, a in zip(expected, actual):
        if len(e) > 1 and e[0] == "/" and e[-1] == "/":
            if not re.search(e[1:-1], a):
                return False
        elif e != a:
            return False
    return True


DIAG = re.compile(r"^(\S+:\d+:\d+|\S+|bzzc): (error|warning|note): ")


def diags(lines, kinds):
    """The lines of compiler messages of the given kinds."""
    return [line for line in lines if (m := DIAG.match(line)) and m.group(2) in kinds]


def execute(args, test):
    """Returns (problem or None, output lines)."""
    env = dict(os.environ)
    here = os.path.dirname(os.path.abspath(args.script))
    env["BUZZ_INCLUDE_PATH"] = ":".join([here, os.path.join(here, "lib")] + args.include)
    env.setdefault("ASAN_OPTIONS", "detect_leaks=0")
    env["UBSAN_OPTIONS"] = "halt_on_error=1:" + env.get("UBSAN_OPTIONS", "")
    options = list(test["bzzc"])
    if args.robot and "--robot" not in options:
        options += ["--robot", args.robot]
    with tempfile.TemporaryDirectory(prefix="buzztest") as tmp:
        base = os.path.join(tmp, "t")
        status, out = run([args.bzzc] + options +
                          ["-b", base + ".bo", "-d", base + ".bdb", args.script],
                          env, test["timeout"])
        out = clean(out, False)
        if status == "timeout" or status < 0 or "Sanitizer" in "".join(out):
            return f"compiler crashed or hung ({status})", out
        if status != 0:
            if test["compile_error"]:
                out = diags(out, ("error", "warning", "note") if test["warnings"] else ("error",))
                ok = matches(test["expected"], out) if test["expected"] else True
                return None if ok else "wrong compiler message", out
            return "does not compile", out
        if test["compile_error"]:
            return "compiles, but it should not", []
        warnings = diags(out, ("warning", "note"))
        if test["compile_only"]:
            if "--check" in options and os.path.exists(base + ".bo"):
                return "bzzc --check wrote a file", warnings
            ok = matches(test["expected"], warnings)
            return None if ok else "wrong compiler messages", warnings
        if warnings and not test["warnings"]:
            return "unexpected compiler warnings (add '#@ warnings' if they are expected)", warnings
        if args.bzzparse and args.bzzasm and not test["bzzc"]:
            alt = os.path.join(tmp, "alt")
            for cmd in ([args.bzzparse, args.script, alt + ".basm"],
                        [args.bzzasm, alt + ".basm", alt + ".bo", alt + ".bdb"]):
                status, out = run(cmd, env, test["timeout"])
                if status != 0:
                    return f"bzzc compiles it, but {os.path.basename(cmd[0])} fails ({status})", \
                        clean(out, False)
            for ext in (".bo", ".bdb"):
                if not filecmp.cmp(base + ext, alt + ext, shallow=False):
                    return f"bzzparse and bzzasm make a different {ext} file than bzzc", []
        status, out = run([args.bzzsim] + test["sim"] + [base + ".bo", base + ".bdb"],
                          env, test["timeout"])
    single = "-n" in test["sim"] and test["sim"][test["sim"].index("-n") + 1] == "1"
    lines = clean(out, single)
    if status == "timeout":
        return f"still running after {test['timeout']:.0f} s", lines
    if status < 0 or "runtime error:" in out or "AddressSanitizer" in out:
        return f"crashed ({status})", lines
    if test["warnings"]:
        lines = warnings + lines
    if test["count"]:
        tally = {}
        for line in lines:
            line = re.sub(r"^\[\d+\] ?", "", line)
            tally[line] = tally.get(line, 0) + 1
        lines = [f"{n}x {line}" for line, n in sorted(tally.items())]
    if not matches(test["expected"], lines):
        return "wrong output", lines
    return None, lines


def main():
    p = argparse.ArgumentParser(description=__doc__,
                                formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("script")
    p.add_argument("--bzzc", required=True)
    p.add_argument("--bzzparse", help="also compile with bzzparse and bzzasm")
    p.add_argument("--bzzasm")
    p.add_argument("--bzzsim", required=True)
    p.add_argument("-I", "--include", action="append", default=[])
    p.add_argument("--robot", help="robot description for bzzc")
    p.add_argument("--sanitized", action="store_true",
                   help="the tools were built with sanitizers")
    p.add_argument("-v", "--verbose", action="store_true",
                   help="show the output of known bugs too")
    args = p.parse_args()
    test, marks = parse(args.script)
    if args.sanitized:
        test["timeout"] *= 10
    known = marks.get("xfail") or marks.get(
        "xfail-sanitized" if args.sanitized else "xfail-release")
    problem, lines = execute(args, test)
    if problem and known:
        print(f"known bug ({known}): {problem}")
        if args.verbose:
            print("\n".join("    " + line for line in lines[:12]))
        return 0
    if problem:
        print(f"FAILED: {problem}\n--- expected")
        print("\n".join(test["expected"]))
        print("--- actual")
        print("\n".join(lines[:60]))
        return 1
    if known:
        print(f"FIXED: this test was marked as a known bug ({known}) but it passes.\n"
              "Remove its xfail line.")
        return 1
    print("passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
