"""Bind a packaged Android seed to the source inputs used by the port."""
import hashlib
import json
from pathlib import Path
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]


def inputs():
    h = hashlib.sha256()
    paths = [HERE/"build-binaries.sh", HERE/"port-android.sh", HERE/"embed.py",
             ROOT/"tools/core_overlay.py", ROOT/"LICENSE"]
    for folder in ("bridge", "route", "patches", "overlay", "../../common/core"):
        paths.extend(p for p in (HERE/folder).resolve().rglob("*")
                     if p.suffix in {".go", ".json", ".patch"})
    for path in sorted(paths, key=lambda p: p.as_posix()):
        h.update(path.relative_to(ROOT).as_posix().encode() + b"\0")
        h.update(hashlib.sha256(path.read_bytes()).digest())
    return h.hexdigest()


def metadata(data, version, revision, fingerprint):
    return {"version":version, "revision":revision, "inputs":fingerprint,
            "sha256":hashlib.sha256(data).hexdigest()}


def verify(path, data, custom):
    sidecar = Path(str(path)+".json")
    if not sidecar.is_file():
        raise FileNotFoundError(f"Missing {sidecar}. Rebuild with tools/android/core/build-binaries.sh")
    record = json.loads(sidecar.read_text("utf8"))
    if not isinstance(record, dict):
        raise ValueError(f"Invalid Android seed metadata: {sidecar}")
    version = json.loads((ROOT/"desktop/core-lock.json").read_text("utf8"))["version"]
    revision = json.loads((ROOT/"tools/core-revisions.json").read_text("utf8"))["android"]
    if custom:
        version, revision = record["version"], record["revision"]
    if record != metadata(data, version, revision, inputs()):
        raise ValueError("Stale Android seed or source inputs. Run tools/android/core/build-binaries.sh")


if __name__ == "__main__":
    if len(sys.argv) == 1:
        print(inputs())
    else:
        binary, version, revision, fingerprint = sys.argv[1:]
        if fingerprint != inputs():
            raise SystemExit("Android core inputs changed during build")
        print(json.dumps(metadata(Path(binary).read_bytes(), version, int(revision), fingerprint)))
