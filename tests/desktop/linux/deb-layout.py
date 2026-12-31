#!/usr/bin/env python3
"""Synthetic fixtures: root's ability to read is not a user permission test."""
from pathlib import Path
import io,sys,tarfile,unittest
sys.path.insert(0,str(Path(__file__).resolve().parents[3]))
from tools.desktop.check_deb_layout import REQUIRED, REMOVED_EXTENSION_DIR, RETIRED_SELECTOR, RETIRED_DRIVE, check_stream

def fixture(modes, omit=(), ownership=None, extra=()):
    b=io.BytesIO()
    with tarfile.open(fileobj=b,mode="w") as tar:
        for n in sorted(REQUIRED - set(omit)):
            m=tarfile.TarInfo(n);m.type=tarfile.DIRTYPE;m.uid=m.gid=0
            m.mode=modes.get(n,0o755)
            if ownership and n in ownership:m.uid,m.gid=ownership[n]
            tar.addfile(m)
        for path, kind in extra:
            m=tarfile.TarInfo(path);m.type=kind;m.uid=m.gid=0;m.mode=0o755
            tar.addfile(m)
    b.seek(0);return b

class Layout(unittest.TestCase):
    def test_public(self):check_stream(fixture({}))
    def test_private_parent(self):
        for n in (".","usr/share/applications","usr/lib/systemd/system"):
            with self.subTest(n=n),self.assertRaisesRegex(ValueError,"Non-public directory"):
                check_stream(fixture({n:0o770}))
    def test_missing_parent(self):
        with self.assertRaisesRegex(ValueError,"Missing required"):
            check_stream(fixture({},omit=("usr/lib/tailnova",)))
    def test_removed_extension(self):
        for path, kind in ((REMOVED_EXTENSION_DIR, tarfile.DIRTYPE),
                           (REMOVED_EXTENSION_DIR+"/extensions/tailnova-nautilus.py", tarfile.REGTYPE)):
            with self.subTest(path=path), self.assertRaisesRegex(ValueError, "Removed file-manager extension"):
                check_stream(fixture({}, extra=((path, kind),)))
    def test_retired_selector(self):
        with self.assertRaisesRegex(ValueError,"Retired backend selector"):
            check_stream(fixture({},extra=((RETIRED_SELECTOR,tarfile.REGTYPE),)))
    def test_retired_drive(self):
        with self.assertRaisesRegex(ValueError,"Retired Python Taildrive helper"):
            check_stream(fixture({},extra=((RETIRED_DRIVE,tarfile.REGTYPE),)))
    def test_wrong_owner(self):
        with self.assertRaisesRegex(ValueError,"Non-public directory"):
            check_stream(fixture({},ownership={"usr":(1000,1000)}))
if __name__=="__main__":unittest.main()
