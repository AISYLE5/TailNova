"""Navigate the actual local pipe, without a daemon, mount, desktop or network."""
import base64, os, subprocess, sys
from pathlib import Path
root = Path(__file__).resolve().parents[2]
if os.getuid() == 0:
    print("SKIP desktop-user helper as root"); sys.exit(0)
with subprocess.Popen([sys.executable, root/"desktop/linux/taildrive.py"], stdin=subprocess.PIPE,
                      stdout=subprocess.PIPE, env=dict(os.environ, LC_ALL="C.UTF-8")) as worker:
    def read():
        kind, *items = worker.stdout.readline().rstrip().split(bytes([9]))
        return kind, [base64.b64decode(x).decode() for x in items]
    def answer(raw):
        worker.stdin.write(raw+bytes([10])); worker.stdin.flush()
    kind, fields = read()
    assert kind == b"home" and "drive:share" in fields[0]
    answer(base64.b64encode(b"3"))
    kind, fields = read()
    assert kind == b"menu" and "Mount at an empty directory" in fields
    answer(b"-")
    assert read()[0] == b"home"
    worker.stdin.close()
    assert worker.wait(timeout=5) == 0
print("PASS inline Linux sharing navigation")
