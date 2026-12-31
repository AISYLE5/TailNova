"""Offline publication-signing regression; ephemeral test key only."""
import base64
import json
import lzma
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0,str(Path(__file__).resolve().parents[2]))
from tools import core_sign, install_manifest, release


class CoreSign(unittest.TestCase):
    def setUp(self):
        self.desktop={"repo":"AISYLE5/TailNova","version":"1.2.3","revision":2,"protocol":1,
                      "assets":{"windows-arm64":{"size":8,"sha256":"b"*64},"linux-amd64":{"size":7,"sha256":"a"*64}}}
        self.android={"repo":"AISYLE5/TailNova","version":"1.2.3","revision":2,"publishedAtEpoch":123,
                      "assets":{"arm64":"tailscale_1.2.3_abi1_r2_arm64.tgz"},"size":7,"sha256":"a"*64}

    def test_canonical_messages(self):
        self.assertEqual(core_sign.signing_bytes(self.desktop,"desktop"),
            ("TailNova/core/desktop/v1\nAISYLE5/TailNova\n1.2.3\n2\n1\nlinux-amd64\n7\n"+"a"*64+"\nwindows-arm64\n8\n"+"b"*64+"\n").encode())
        self.assertEqual(core_sign.signing_bytes(self.android,"android"),
            ("TailNova/core/android/v1\nAISYLE5/TailNova\n1.2.3\n2\n123\ntailscale_1.2.3_abi1_r2_arm64.tgz\n7\n"+"a"*64+"\n").encode())

    def test_release_requires_key(self):
        with patch.dict(os.environ,{"TAILNOVA_RELEASE_BUILD":"1","TAILNOVA_RELEASE_PUBLIC_KEY":""}):
            with self.assertRaises(ValueError):core_sign.public_key()
            os.environ["TAILNOVA_RELEASE_PUBLIC_KEY"] = "0"*64
            with self.assertRaisesRegex(ValueError, "pinned identity"):
                core_sign.public_key()

    def test_unpublished_channel_blocks_shipping(self):
        with patch.dict(os.environ, {"HTTPS_PROXY":"http://localhost"}), \
             patch.object(release.core_release, "get_remote", return_value={}), \
             patch.object(release.core_release, "gh", side_effect=[
                 subprocess.CompletedProcess([], 0, '{"id":1}'),
                 subprocess.CompletedProcess([], 0, '{"status":"unpublished"}')]):
            with self.assertRaisesRegex(ValueError, "still unpublished"):
                release.check_online()

    def test_release_rejects_wrong_apk_signer(self):
        info = "Signer #1 certificate SHA-256 digest: " + "a"*64
        with patch.object(release.android, "run", return_value=info):
            with self.assertRaisesRegex(ValueError, "signer certificate"):
                release.android.verify_apk(Path("app.apk"), "1.2.3", 1, "b"*64, [], Path("."))

    def test_installer_key_must_be_in_the_correct_updater(self):
        key = "b"*64
        channel = b"/main/feeds/desktop-core-update.json"
        header = b"MZ" + bytes(58) + (64).to_bytes(4, "little") + b"PE\0\0\x64\x86"
        def installer(*records):
            payload = b"".join(len(r).to_bytes(4, "little")+r for r in records)
            compressed = lzma.compress(payload, format=lzma.FORMAT_RAW,
                filters=[dict(id=lzma.FILTER_LZMA1, dict_size=8 << 20)])
            return b"\xef\xbe\xad\xdeNullsoftInst"+bytes(8)+b"\x5d\x00\x00\x80\x00"+compressed
        valid = header + channel + key.encode()
        found = release.windows_updater(installer(header, valid))
        release.check_updater(found, "windows", "amd64", key)
        with self.assertRaises(ValueError):
            release.check_updater(found, "windows", "arm64", key)
        with self.assertRaises(ValueError):
            release.windows_updater(installer(valid, valid))
        with self.assertRaises(ValueError):
            other = release.windows_updater(installer(key.encode(), header+channel))
            release.check_updater(other, "windows", "amd64", key)
        elf = b"\x7fELF\x02\x01"+bytes(12)+b"\xb7\0"+channel
        release.check_updater(elf+key.encode(), "linux", "arm64", key)
        with self.assertRaises(ValueError):
            release.check_updater(elf, "linux", "arm64", key)

    @unittest.skipUnless(shutil.which(core_sign.openssl()),"OpenSSL unavailable; CI Linux requires it")
    def test_signed_bytes_reject_tampering(self):
        with tempfile.TemporaryDirectory() as d:
            root=Path(d);private=root/'fixture.pem';public=root/'public.pem';manifest=root/'feed.json';sig=root/'sig';msg=root/'message'
            openssl = core_sign.openssl()
            subprocess.run([openssl,'genpkey','-algorithm','ED25519','-out',private],check=True)
            der=subprocess.check_output([openssl,'pkey','-in',private,'-pubout','-outform','DER'])
            subprocess.run([openssl,'pkey','-in',private,'-pubout','-out',public],check=True)
            env={"TAILNOVA_RELEASE_BUILD":"0","TAILNOVA_RELEASE_PUBLIC_KEY":der[-32:].hex(),"TAILNOVA_RELEASE_PRIVATE_KEY_FILE":str(private)}
            for target,feed in [('desktop',self.desktop),('android',self.android)]:
                manifest.write_text(json.dumps(feed))
                with patch.dict(os.environ,env):core_sign.sign(manifest,target)
                signed=json.loads(manifest.read_text());sig.write_bytes(base64.b64decode(signed['signature']));msg.write_bytes(core_sign.signing_bytes(signed,target))
                verify=[openssl,'pkeyutl','-verify','-rawin','-pubin','-inkey',public,'-sigfile',sig,'-in',msg]
                self.assertEqual(subprocess.run(verify,capture_output=True).returncode,0)
                signed['revision']+=1;msg.write_bytes(core_sign.signing_bytes(signed,target))
                self.assertNotEqual(subprocess.run(verify,capture_output=True).returncode,0)
                with patch.dict(os.environ,dict(env,TAILNOVA_RELEASE_PUBLIC_KEY="0"*64)):
                    with self.assertRaisesRegex(ValueError,"does not match"): core_sign.sign(manifest,target)
            files=[]
            for name in sorted(install_manifest.asset_names("1.2.3")):
                p=root/name;p.write_bytes(name.encode());files.append(p)
            with patch.dict(os.environ,env): signed_manifest=install_manifest.create(root,"1.2.3")
            self.assertEqual(install_manifest.verify(signed_manifest,env["TAILNOVA_RELEASE_PUBLIC_KEY"],files),"1.2.3")
            files[0].write_bytes(b"tampered")
            with self.assertRaisesRegex(ValueError,"does not match"):
                install_manifest.verify(signed_manifest,env["TAILNOVA_RELEASE_PUBLIC_KEY"],files)
            with self.assertRaises(ValueError):install_manifest.verify(signed_manifest,"0"*64,files[1:])
            files[0].unlink()
            with patch.dict(os.environ,env), self.assertRaisesRegex(ValueError,"Missing or empty"):
                install_manifest.create(root,"1.2.3")

if __name__=='__main__':unittest.main()
