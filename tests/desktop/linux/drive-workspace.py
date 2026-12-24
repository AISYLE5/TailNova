"""Navigate the actual local pipe, without a daemon, mount, desktop or network."""
import base64
import os
import select
import subprocess
import sys
from fixture_support import SUITE, require_desktop_user

require_desktop_user()
with subprocess.Popen([sys.executable, SUITE / "workspace-fixture.py"], stdin=subprocess.PIPE,
                      stdout=subprocess.PIPE, env=dict(os.environ, LC_ALL="C.UTF-8")) as worker:
    def read():
        assert select.select([worker.stdout], [], [], 5)[0], "fixture response timed out"
        line = worker.stdout.readline()
        assert line.endswith(b"\n"), f"incomplete fixture response: {line!r}"
        kind, *items = line[:-1].split(b"\t")
        return kind, [base64.b64decode(x, validate=True).decode() for x in items]

    def answer(raw):
        worker.stdin.write(raw + b"\n")
        worker.stdin.flush()

    try:
        kind, fields = read()
        assert kind == b"workspace" and fields[0] == "" and fields[3] == "fixture"
        answer(base64.b64encode(b"advanced"))
        kind, fields = read()
        assert kind == b"menu" and "Mount at an empty directory" in fields
        answer(b"-")
        assert read()[0] == b"workspace"
        worker.stdin.close()
        assert worker.wait(timeout=5) == 0
    finally:
        if worker.poll() is None:
            worker.kill()
            worker.wait(timeout=5)
print("PASS inline Linux sharing navigation")
