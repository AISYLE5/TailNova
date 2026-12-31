"""Canonical Ed25519 release manifest signing. No private key is generated or stored.

Production packaging pins TAILNOVA_RELEASE_PUBLIC_KEY (32-byte lowercase hex).
Publication separately reads TAILNOVA_RELEASE_PRIVATE_KEY_FILE (PEM PKCS8).
"""
import argparse
import base64
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile


def openssl():
    found = shutil.which("openssl")
    if not found and os.name == "nt" and (git := shutil.which("git")):
        bundled = Path(git).resolve().parents[1] / "mingw64/bin/openssl.exe"
        if bundled.is_file():
            return str(bundled)
    return found or "openssl"


def release_identity():
    data = json.loads(Path(__file__).with_name("release-identity.json").read_text("utf-8"))
    for name in ("publicKey", "apkCertificateSHA256"):
        if not re.fullmatch(r"[a-f0-9]{64}", data[name]):
            raise ValueError(f"Invalid release identity: {name}")
    return data


def public_key(required=False):
    key = os.environ.get("TAILNOVA_RELEASE_PUBLIC_KEY", "")
    if not key and not required and os.environ.get("TAILNOVA_RELEASE_BUILD") != "1":
        return ""
    if not re.fullmatch("[a-f0-9]{64}",key):
        raise ValueError("Set TAILNOVA_RELEASE_PUBLIC_KEY to the trusted Ed25519 public key (64 lowercase hex characters)")
    if os.environ.get("TAILNOVA_RELEASE_BUILD") == "1" and key != release_identity()["publicKey"]:
        raise ValueError("Configured release public key differs from the pinned identity")
    return key


def signing_bytes(feed, platform):
    if platform == "desktop":
        value = f"TailNova/core/desktop/v1\n{feed['repo']}\n{feed['version']}\n{feed['revision']}\n{feed['protocol']}\n"
    elif platform == "android":
        value = (f"TailNova/core/android/v1\n{feed['repo']}\n{feed['version']}\n{feed['revision']}\n"
                 f"{feed['publishedAtEpoch']}\n{feed['assets']['arm64']}\n{feed['size']}\n{feed['sha256']}\n")
    elif platform == "installers":
        value = f"TailNova/installers/v1\n{feed['repo']}\n{feed['version']}\n"
    else:
        raise ValueError("Unknown release target")
    if platform != 'android':
        for name, asset in sorted(feed['assets'].items()):
            value += f"{name}\n{asset['size']}\n{asset['sha256']}\n"
    return value.encode('ascii')


def sign(path, platform):
    key = public_key(required=True)
    private = Path(os.environ["TAILNOVA_RELEASE_PRIVATE_KEY_FILE"])
    # Ed25519 SPKI OID and BIT STRING prefix; refuse a mismatched signing key.
    der = subprocess.check_output([openssl(),"pkey","-in",str(private),"-pubout","-outform","DER"])
    if der.hex() != "302a300506032b6570032100" + key:
        raise ValueError("Release signing key does not match the pinned public key")
    feed = json.loads(path.read_text('utf-8'))
    with tempfile.TemporaryDirectory() as td:
        msg = Path(td)/"message"
        msg.write_bytes(signing_bytes(feed,platform))
        signature = subprocess.check_output([openssl(),"pkeyutl","-sign","-rawin","-inkey",str(private),"-in",str(msg)])
    if len(signature) != 64: raise ValueError("Unexpected Ed25519 signature length")
    feed['signature'] = base64.b64encode(signature).decode('ascii')
    verify_signature(feed, platform, key)
    path.write_text(json.dumps(feed,indent=2)+'\n','utf-8')


def verify_signature(feed, platform, trusted_key):
    if not re.fullmatch(r"[a-f0-9]{64}",trusted_key):
        raise ValueError("Expected independently trusted Ed25519 public key (64 lowercase hex characters)")
    signature=base64.b64decode(feed["signature"],validate=True)
    if len(signature)!=64:
        raise ValueError("Invalid release signature")
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);pub=root/"public.der";msg=root/"message";sig=root/"signature"
        pub.write_bytes(bytes.fromhex("302a300506032b6570032100"+trusted_key));msg.write_bytes(signing_bytes(feed,platform));sig.write_bytes(signature)
        verify=subprocess.run([openssl(),"pkeyutl","-verify","-rawin","-pubin","-keyform","DER","-inkey",str(pub),"-sigfile",str(sig),"-in",str(msg)],capture_output=True)
        if verify.returncode:
            raise ValueError("Release signature does not match the trusted key")


if __name__ == '__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('platform',choices=['desktop','android','installers'])
    p.add_argument('path',type=Path)
    a=p.parse_args();sign(a.path,a.platform)
