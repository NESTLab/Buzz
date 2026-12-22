#!/usr/bin/env python3
"""Damages Buzz scripts or bytecode, and checks that nothing crashes or hangs.

  fuzz_files.py --what script    --bzzc C [--bzzasm A] [--robot R.bzi...] files.bzz...
  fuzz_files.py --what bytecode  --bzzc C --bzzsim S files.bzz...

Errors are fine, crashes are not. Scripts are compiled with random options among
--std=1, --migrate and -w, and with the robot descriptions given with --robot;
some of the robot descriptions are damaged too. With --bzzasm, the assembly of each damaged
script that compiles is assembled again, and must give the same bytecode. The first input that crashes is kept in the
current directory. Same seed, same inputs.

Bytecode is compiled for both targets. Most damaged bytecode of version 2 gets the
fingerprint of its damaged bytes, so that the check of the code sees the damage instead of
the fingerprint. Damaged bytecode that passes the check can loop forever, and the VM has no
limit on instructions until M3 step 4 (D23): until then, bytecode that hangs is counted but
is not a failure.
"""

import argparse
import filecmp
import os
import random
import re
import shutil
import subprocess
import sys
import tempfile

TOKENS = ["{", "}", "(", ")", "[", "]", ",", ".", "=", "==", "+", "-", "^", "%", "not", "and",
          "or", "if", "else", "while", "for", "var", "function", "return", "nil", "include",
          '"', "'", "#", "\n", "0", "1.5", "x", "self", "\\", "\x00", "@@",
          # Buzz 2
          "?", ":", "??", "+=", "-=", "*=", "/=", "%=", "...", "!", "0x1F", "1e-3", "0x", "1e",
          "\\x41", "\\x", "break", "continue", "true", "false", "import", "strict", "_"]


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


def fnv1a(data):
    h = 14695981039346656037
    for b in data:
        h = ((h ^ b) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return h


def damage_bcode(data, rnd):
    """Damages bytecode; version 2 mostly keeps a valid fingerprint."""
    data = damage_bytes(data, rnd)
    if len(data) >= 16 and data[:4] == b"\0\0BZ" and rnd.random() < 0.8:
        data = data[:8] + fnv1a(data[16:]).to_bytes(8, "little") + data[16:]
    return data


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
    p.add_argument("--bzzc", required=True)
    p.add_argument("--bzzasm")
    p.add_argument("--bzzsim")
    p.add_argument("--seed", type=int, default=1)
    p.add_argument("-n", "--iterations", type=int, default=200)
    p.add_argument("-I", "--include", action="append", default=[])
    p.add_argument("--robot", action="append", default=[])
    p.add_argument("files", nargs="+")
    args = p.parse_args()
    rnd = random.Random(args.seed)
    env = dict(os.environ)
    env["BUZZ_INCLUDE_PATH"] = ":".join(args.include)
    env.setdefault("ASAN_OPTIONS", "detect_leaks=0")
    bad = 0
    hangs = 0
    kept = None
    with tempfile.TemporaryDirectory(prefix="buzzfuzz") as tmp:
        base = os.path.join(tmp, "t")
        script, basm, bo, bdb = (base + e for e in (".bzz", ".basm", ".bo", ".bdb"))
        good = []
        if args.what == "bytecode":
            for f in args.files:
                for target in ("buzz2", "classic"):
                    if run([args.bzzc, "--target=" + target, "-b", bo, "-d", bdb, f], env):
                        continue
                    if os.path.exists(bo):
                        good.append((open(bo, "rb").read(), open(bdb, "rb").read()))
                        os.remove(bo)
        for _ in range(args.iterations):
            if args.what == "script":
                text = damage_script(open(rnd.choice(args.files)).read(), rnd)
                with open(script, "w") as f:
                    f.write(text)
                for f in (bo, bdb, basm):
                    if os.path.exists(f):
                        os.remove(f)
                options = [o for o in ("--std=1", "--migrate", "-w") if rnd.random() < 0.15]
                for r in args.robot:
                    if rnd.random() < 0.5:
                        options += ["--robot", r]
                if args.robot and rnd.random() < 0.2:
                    robot = base + "_robot.bzi"
                    with open(robot, "w") as f:
                        f.write(damage_script(open(rnd.choice(args.robot)).read(), rnd))
                    options += ["--robot", robot]
                problem = run([args.bzzc] + options + ["-b", bo, "-d", bdb, "-a", basm, script], env)
                if not problem and args.bzzasm and os.path.exists(bo):
                    problem = run([args.bzzasm, basm, base + "2.bo", base + "2.bdb"], env)
                    if not problem and not (filecmp.cmp(bo, base + "2.bo", shallow=False) and
                                            filecmp.cmp(bdb, base + "2.bdb", shallow=False)):
                        problem = "bzzasm makes different files from the assembly of bzzc"
                culprit = script
            else:
                code, debug = rnd.choice(good)
                with open(bo, "wb") as f:
                    f.write(damage_bcode(code, rnd))
                with open(bdb, "wb") as f:
                    f.write(debug)
                problem = run([args.bzzsim, "-n", "1", "-s", "2", bo, bdb], env)
                culprit = bo
            if problem == "hangs" and args.what == "bytecode":
                hangs += 1
                problem = None
            if problem:
                bad += 1
                if not kept:
                    kept = "fuzz-crash" + os.path.splitext(culprit)[1]
                    shutil.copy(culprit, kept)
                    print(f"{problem}; input saved as {kept}")
    if hangs:
        print(f"{hangs} damaged bytecode files loop forever (no instruction limit before M3 step 4)")
    print(f"{bad} of {args.iterations} damaged inputs crashed or hung")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
