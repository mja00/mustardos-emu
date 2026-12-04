#!/usr/bin/env python3
"""Run a shell command in the guest over the debug virtio console.

guest-sh.py 'cmd ...'     run and print output (exit status is returned)
guest-sh.py               interactive pass-through (Ctrl-] to quit)
"""

import os
import select
import socket
import sys
import time
import uuid

STATE = os.environ.get("STATE", os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "state"))
SOCK = os.environ.get("CONSOLE_SOCK", os.path.join(STATE, "console.sock"))


def run(cmd, timeout):
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.connect(SOCK)
    begin, end = uuid.uuid4().hex, uuid.uuid4().hex
    # Ctrl-C clears anything a previous timed-out call left running; echo goes off for tidiness
    s.sendall(b"\x03\nstty -echo 2>/dev/null\n")
    # Markers are split in the command line so a terminal echo of it never matches them
    s.sendall(f'echo "{begin[:8]}""{begin[8:]}"; ( {cmd} ) 2>&1; echo "{end[:8]}""{end[8:]} $?"\n'.encode())
    buf = b""
    deadline = time.time() + timeout
    while time.time() < deadline:
        r, _, _ = select.select([s], [], [], 0.2)
        if r:
            chunk = s.recv(65536)
            if not chunk:
                break
            buf += chunk
            text = buf.decode(errors="replace").replace("\r", "")
            start = text.find(begin + "\n")
            idx = text.rfind(end + " ")
            if start >= 0 and idx >= 0 and "\n" in text[idx:]:
                sys.stdout.write(text[start + len(begin) + 1 : idx])
                return int(text[idx + len(end) + 1 :].split()[0])
    sys.stdout.write(buf.decode(errors="replace"))
    print("\n[guest-sh: timed out]", file=sys.stderr)
    return 124


def interactive():
    import termios
    import tty

    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.connect(SOCK)
    old = termios.tcgetattr(0)
    tty.setraw(0)
    try:
        s.sendall(b"\n")
        while True:
            r, _, _ = select.select([s, 0], [], [])
            if s in r:
                data = s.recv(65536)
                if not data:
                    break
                os.write(1, data)
            if 0 in r:
                data = os.read(0, 1024)
                if b"\x1d" in data:
                    break
                s.sendall(data)
    finally:
        termios.tcsetattr(0, termios.TCSADRAIN, old)


if __name__ == "__main__":
    if len(sys.argv) > 1:
        sys.exit(run(" ".join(sys.argv[1:]), float(os.environ.get("TIMEOUT", "60"))))
    interactive()
