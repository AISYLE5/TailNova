#!/usr/bin/env python3
"""Synthetic fixtures: root's ability to read is not a user permission test."""
from pathlib import Path
import io,sys,tarfile,unittest
sys.path.insert(0,str(Path(__file__).resolve().parents[3]))
from tools.desktop.check_deb_layout import REQUIRED,check_stream

def fixture(modes, omit=(), ownership=None):
    b=io.BytesIO()
    with tarfile.open(fileobj=b,mode="w") as tar:
        for n in sorted(REQUIRED - set(omit)):
            m=tarfile.TarInfo(n);m.type=tarfile.DIRTYPE;m.uid=m.gid=0
            m.mode=modes.get(n,0o755)
            if ownership and n in ownership:m.uid,m.gid=ownership[n]
            tar.addfile(m)
    b.seek(0);return b

class Layout(unittest.TestCase):
    def test_public(self):check_stream(fixture({}))
    def test_private_parent(self):
        for n in (".","usr/share/nautilus-python","usr/lib/systemd/system"):
            with self.subTest(n=n),self.assertRaisesRegex(ValueError,"Non-public directory"):
                check_stream(fixture({n:0o770}))
    def test_missing_parent(self):
        with self.assertRaisesRegex(ValueError,"Missing required"):
            check_stream(fixture({},omit=("usr/lib/tailnova",)))
    def test_wrong_owner(self):
        with self.assertRaisesRegex(ValueError,"Non-public directory"):
            check_stream(fixture({},ownership={"usr":(1000,1000)}))
if __name__=="__main__":unittest.main()
