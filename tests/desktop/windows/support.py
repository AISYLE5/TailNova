"""Windows diagnostics which are deliberately excluded from the safe suite."""
from contextlib import contextmanager
from pathlib import Path
import shutil
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]
DEDICATED = "--dedicated-test-machine"


def require_dedicated():
    if not __debug__:
        raise SystemExit("Do not run diagnostic tests with Python -O; invariant checks must be enabled.")
    if len(sys.argv) < 2 or sys.argv[1] != DEDICATED:
        raise SystemExit(f"Run only on a dedicated test machine; pass {DEDICATED} first.")
    sys.argv.pop(1)


@contextmanager
def diagnostic_directory(prefix):
    base = ROOT / "build/work/tests"
    base.mkdir(parents=True, exist_ok=True)
    base = base.resolve(strict=True)
    path = Path(tempfile.mkdtemp(prefix=prefix, dir=base))
    try:
        yield path
    except BaseException:
        print(f"Fixture kept at {path}", file=sys.stderr)
        raise
    else:
        if path.is_symlink() or path.resolve(strict=True) != path or path.parent != base or not path.name.startswith(prefix):
            raise RuntimeError(f"Refusing to remove unexpected fixture: {path}")
        shutil.rmtree(path)
