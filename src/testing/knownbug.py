#!/usr/bin/env python3
"""Runs a test that is expected to fail because of a known bug.

  knownbug.py "M5 reason" command arguments...

Succeeds while the command fails, also if it crashes. Fails when the command
succeeds: the bug is fixed, so call the command directly from CMakeLists.txt.
"""

import subprocess
import sys

p = subprocess.run(sys.argv[2:], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
if p.returncode == 0:
    sys.exit(f"FIXED: this was a known bug ({sys.argv[1]}) but the test passes")
last = p.stdout.decode("utf-8", "replace").strip().splitlines()[-1:]
print(f"known bug ({sys.argv[1]}): exit status {p.returncode}", *last)
