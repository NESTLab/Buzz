#!/usr/bin/env python3
"""Damages Buzz scripts or bytecode, and checks that nothing crashes or hangs.

  fuzz_files.py --what script    --bzzparse P --bzzasm A files.bzz...
  fuzz_files.py --what bytecode  --bzzparse P --bzzasm A --bzzsim S files.bzz...

Errors are fine, crashes are not. The first input that crashes is kept in the
current directory. Same seed, same inputs.
"""

import argparse
import os
import random
import re
import shutil
import subprocess
import sys
import tempfile

TOKENS = ["{", "}", "(", ")", "[", "]", ",", ".", "=", "==", "+", "-", "^", "%", "not", "and",
          "or", "if", "else", "while", "for", "var", "function", "return", "nil", "include",
          '"', "'", "#", "\n", "0", "1.5", "x", "self", "\\", "\x00", "@@"]


def damage_script(text, rnd):
    parts = re.findall(r"\w+|\s+|[^\w\s]", text)
    for _ in range(rnd.randint(1, 4)):
        if not parts:
            break
        i = rnd.randrange(len(parts))
        op = rnd.randrange(5)
        if op == 0:
            del parts[i]
        elif op == 1:
            parts.insert(i, rnd.choice(TOKENS))
        elif op == 2:
            parts[i] = rnd.choice(TOKENS)
        elif op == 3:
            j = rnd.randrange(len(parts))
            parts[i], parts[j] = parts[j], parts[i]
        else:
            parts = parts[:i]
    return "".join(parts)


def damage_bytes(data, rnd):
    data = bytearray(data)
    if rnd.random() < 0.2:
        return bytes(data[:rnd.randrange(len(data))])
    for _ in range(rnd.randint(1, 4)):
        data[rnd.randrange(len(data))] = rnd.randrange(256)
    return bytes(data)


def run(cmd, env):
    """Returns None, or how it went wrong."""
    try:
        p = subprocess.run(cmd, env=env, timeout=10, stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT)
    except subprocess.TimeoutExpired:
        return "hangs"
    if p.returncode < 0:
        return f"crashes (signal {-p.returncode})"
    if b"Sanitizer" in p.stdout or b"runtime error:" in p.stdout:
        return "sanitizer error: " + p.stdout.decode("utf-8", "replace").strip().splitlines()[0]
    return None


def main():
    p = argparse.ArgumentParser(description=__doc__,
                                formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--what", choices=["script", "bytecode"], required=True)
    p.add_argument("--bzzparse", required=True)
    p.add_argument("--bzzasm", required=True)
    p.add_argument("--bzzsim")
    p.add_argument("--seed", type=int, default=1)
    p.add_argument("-n", "--iterations", type=int, default=200)
    p.add_argument("-I", "--include", action="append", default=[])
    p.add_argument("files", nargs="+")
    args = p.parse_args()
    rnd = random.Random(args.seed)
    env = dict(os.environ)
    env["BUZZ_INCLUDE_PATH"] = ":".join(args.include)
    env.setdefault("ASAN_OPTIONS", "detect_leaks=0")
    bad = 0
    kept = None
    with tempfile.TemporaryDirectory(prefix="buzzfuzz") as tmp:
        base = os.path.join(tmp, "t")
        script, basm, bo, bdb = (base + e for e in (".bzz", ".basm", ".bo", ".bdb"))
        good = []
        if args.what == "bytecode":
            for f in args.files:
                if run([args.bzzparse, f, basm], env) or run([args.bzzasm, basm, bo, bdb], env):
                    continue
                if os.path.exists(bo):
                    good.append((open(bo, "rb").read(), open(bdb, "rb").read()))
                    os.remove(bo)
        for _ in range(args.iterations):
            if args.what == "script":
                text = damage_script(open(rnd.choice(args.files)).read(), rnd)
                with open(script, "w") as f:
                    f.write(text)
                if os.path.exists(basm):
                    os.remove(basm)
                problem = run([args.bzzparse, script, basm], env)
                if not problem and os.path.exists(basm):
                    problem = run([args.bzzasm, basm, bo, bdb], env)
                culprit = script
            else:
                code, debug = rnd.choice(good)
                with open(bo, "wb") as f:
                    f.write(damage_bytes(code, rnd))
                with open(bdb, "wb") as f:
                    f.write(debug)
                problem = run([args.bzzsim, "-n", "1", "-s", "2", bo, bdb], env)
                culprit = bo
            if problem:
                bad += 1
                if not kept:
                    kept = "fuzz-crash" + os.path.splitext(culprit)[1]
                    shutil.copy(culprit, kept)
                    print(f"{problem}; input saved as {kept}")
    print(f"{bad} of {args.iterations} damaged inputs crashed or hung")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
