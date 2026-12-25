"""Check actual EXE payload vs. target images without installing or touching SCM.
The outer NSIS/SysPlugins bootstrap is x86 (including for ARM64). Its PE machine
is not evidence for the installed architecture, so inspect the solid payload.
"""
import argparse
import hashlib
import json
import lzma
from pathlib import Path
import sys
import zipfile
ROOT=Path(__file__).resolve().parents[3]
sys.path.insert(0,str(ROOT))
from tools.desktop import core, updater
from tools.desktop.core import verify_windows_pe,names

def contents(exe):
    b=exe.read_bytes()
    marker=b'\xef\xbe\xad\xdeNullsoftInst';p=b.index(marker)+len(marker)+8
    props=b[p]; dictionary=int.from_bytes(b[p+1:p+5],"little")
    if props>=225 or not 4096<=dictionary<=128<<20: raise ValueError('unexpected NSIS compression header')
    f=dict(id=lzma.FILTER_LZMA1,dict_size=dictionary,lc=props%9,lp=(props//9)%5,pb=props//45)
    d=lzma.LZMADecompressor(format=lzma.FORMAT_RAW,filters=[f])
    payload=d.decompress(b[p+5:],max_length=192<<20)
    if not d.eof: raise ValueError('truncated/oversize NSIS payload')
    return payload

def check(arch,installer,release=None):
    body=contents(installer)
    # Inspect only already-built artifacts. Never fetch or rebuild a seed.
    lock, cache_id=core.cache_identity('windows')
    seed=core.CACHE/cache_id/('windows-'+arch)
    core.verify(seed,'windows',arch,lock)
    gui=ROOT/('build/native-arm64' if arch=='arm64' else 'build/native')/'TailNova.exe'
    cli=ROOT/'build/core-updater'/updater.cache_identity()/('windows-'+arch)/'tailnova.exe'
    if b"/releases/download/core/" not in cli.read_bytes(): raise ValueError("stale desktop core update URL")
    for p in (gui,cli,*(seed/n for n in ['tailscale.exe','tailscaled.exe','wintun.dll'])):
        verify_windows_pe(p,arch)
        if body.find(p.read_bytes())<0: raise AssertionError(f'wrong or missing payload in {installer.name}: {p.name}')
    if (seed/'seed.json').read_bytes() not in body: raise AssertionError('missing seed manifest')
    if release:
        f=json.loads((release/'desktop-core-update.json').read_text('utf8'));a=f['assets']['windows-'+arch]
        z=release/f"tailnova-core-windows-{arch}-v{f['version']}-r{f['revision']}.zip"
        if z.stat().st_size!=a['size'] or hashlib.sha256(z.read_bytes()).hexdigest()!=a['sha256']:raise ValueError('release asset checksum mismatch')
        with zipfile.ZipFile(z) as archive:
            if json.loads(archive.read('seed.json'))['target']!=['windows',arch]:raise ValueError('release architecture mismatch')
            for n in names('windows'):
                if archive.read(n)!=(seed/n).read_bytes():raise ValueError('different seeded and released '+n)
    print(f'PASS {arch}: installer contains matching native GUI, stable launcher, CLI, daemon and Wintun; core asset verified' if release else f'PASS {arch}: verified installer payload')
if __name__=='__main__':
    p=argparse.ArgumentParser();p.add_argument('arch',choices=['amd64','arm64']);p.add_argument('installer',type=Path);p.add_argument('--release',type=Path)
    args=p.parse_args();check(args.arch,args.installer,args.release)
