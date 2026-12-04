#!/usr/bin/env python3
"""Drive a running emulator through QMP.

qmp.py screenshot out.png      save the current screen
qmp.py press KEY [KEY...]      tap keys (QEMU qcode names, e.g. x ret up esc)
qmp.py hold MS KEY             hold a key for MS milliseconds
qmp.py powerdown               ask muOS to shut down cleanly
qmp.py hmp 'info snapshots'    run a human monitor command
qmp.py cmd '{"execute": ...}'  send a raw QMP command
"""

import json
import os
import socket
import sys
import time

STATE = os.environ.get("STATE", os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "state"))
SOCK = os.environ.get("QMP_SOCK", os.path.join(STATE, "qmp.sock"))


class QMP:
    def __init__(self, path):
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.sock.connect(path)
        self.file = self.sock.makefile("rw")
        self._read()  # greeting
        self.execute("qmp_capabilities")

    def _read(self):
        while True:
            msg = json.loads(self.file.readline())
            if "event" not in msg:
                return msg

    def execute(self, command, **arguments):
        req = {"execute": command}
        if arguments:
            req["arguments"] = arguments
        self.file.write(json.dumps(req) + "\n")
        self.file.flush()
        reply = self._read()
        if "error" in reply:
            raise RuntimeError(reply["error"].get("desc", reply))
        return reply.get("return")


def key_event(qcode, down):
    return {"type": "key", "data": {"down": down, "key": {"type": "qcode", "data": qcode}}}


def main(argv):
    if len(argv) < 2:
        print(__doc__.strip())
        return 2
    q = QMP(SOCK)
    cmd = argv[1]
    if cmd == "screenshot":
        q.execute("screendump", filename=os.path.abspath(argv[2]), format="png")
    elif cmd == "press":
        for qcode in argv[2:]:
            q.execute("input-send-event", events=[key_event(qcode, True)])
            time.sleep(0.08)
            q.execute("input-send-event", events=[key_event(qcode, False)])
            time.sleep(0.25)
    elif cmd == "hold":
        ms, qcode = int(argv[2]), argv[3]
        q.execute("input-send-event", events=[key_event(qcode, True)])
        time.sleep(ms / 1000)
        q.execute("input-send-event", events=[key_event(qcode, False)])
    elif cmd == "powerdown":
        q.execute("system_powerdown")
    elif cmd == "hmp":
        print(q.execute("human-monitor-command", **{"command-line": argv[2]}), end="")
    elif cmd == "cmd":
        req = json.loads(argv[2])
        print(json.dumps(q.execute(req["execute"], **req.get("arguments", {})), indent=2))
    else:
        print(__doc__.strip())
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
