#!/usr/bin/env python3
"""Times the scripts in this folder: the best of a few runs, in seconds.

  bench.py --build DIR               time the tools in a build folder
  bench.py --build DIR --than DIR2   compare with another build
"""

import argparse
import glob
import os
import shlex
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))


def times(build, sim, runs):
    env = dict(os.environ)
    env["BUZZ_INCLUDE_PATH"] = os.path.join(HERE, "..", "swarm", "lib")
    result = {}
    with tempfile.TemporaryDirectory(prefix="buzzbench") as tmp:
        for script in sorted(glob.glob(os.path.join(HERE, "*.bzz"))):
            options = ["-n", "1", "-s", "0"]
            for line in open(script):
                if line.startswith("#@ sim"):
                    options = shlex.split(line[6:])
            base = os.path.join(tmp, "t")
            for cmd in ([f"{build}/buzz/bzzparse", script, base + ".basm"],
                        [f"{build}/buzz/bzzasm", base + ".basm", base + ".bo", base + ".bdb"]):
                subprocess.run(cmd, env=env, check=True, stdout=subprocess.DEVNULL)
            best = None
            for _ in range(runs):
                start = time.perf_counter()
                subprocess.run([sim] + options + [base + ".bo", base + ".bdb"], check=True,
                               env=env, stdout=subprocess.DEVNULL)
                t = time.perf_counter() - start
                best = t if best is None else min(best, t)
            result[os.path.basename(script)[:-4]] = best
    return result


def main():
    p = argparse.ArgumentParser(description=__doc__,
                                formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--build", required=True)
    p.add_argument("--than")
    p.add_argument("--runs", type=int, default=3)
    args = p.parse_args()
    new = times(args.build, f"{args.build}/testing/bzzsim", args.runs)
    old = None
    if args.than:
        sim = f"{args.than}/testing/bzzsim"
        if not os.path.exists(sim):
            sys.exit(f"{sim} not found: build that version together with testing/sim")
        old = times(args.than, sim, args.runs)
    for name, t in new.items():
        line = f"{name:10s} {t:8.3f} s"
        if old:
            line += f"   was {old[name]:8.3f} s   {old[name] / t:5.1f}x"
        print(line)


if __name__ == "__main__":
    main()
