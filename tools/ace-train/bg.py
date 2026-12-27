#!/usr/bin/env python3
"""Run a long step detached (its own session), so it keeps going if the Terminal or a remote
connection closes. Output is appended to LOGFILE; the PID is printed.

    python3 bg.py transcribe.log python3 transcribe.py --data ~/ace-data
"""
import subprocess, sys

if len(sys.argv) < 3:
    sys.exit(__doc__)
log = open(sys.argv[1], "ab")
p = subprocess.Popen(sys.argv[2:], stdout=log, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL,
                     start_new_session=True)
print(p.pid)
