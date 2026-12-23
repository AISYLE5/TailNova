#!/usr/bin/env python3
"""Synthetic fixtures: root's ability to read is not a user permission test."""
from pathlib import Path
import io,sys,tarfile,unittest
sys.path.insert(0,str(Path(__file__).resolve().parents[2]))
from tools.desktop.check_deb_layout import REQUIRED,check_stream

def fixture(modes):
    b=io.BytesIO()
    with tarfile.open(fileobj=b,mode="w") as tar:
        for n in sorted(REQUIRED):
            m=tarfile.TarInfo(n);m.type=tarfile.DIRTYPE;m.uid=m.gid=0
            m.mode=modes.get(n,0o755);tar.addfile(m)
    b.seek(0);return b

class Layout(unittest.TestCase):
    def test_public(self):check_stream(fixture({}))
    def test_private_parent(self):
        for n in (".","usr/share/nautilus-python","usr/lib/systemd/system/tailscaled.service.d"):
            with self.subTest(n=n),self.assertRaisesRegex(ValueError,"Non-public directory"):
                check_stream(fixture({n:0o770}))
if __name__=="__main__":unittest.main()
