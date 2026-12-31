"""Produce the immutable, reproducible Android core release archive."""
import argparse
import gzip
import json
from pathlib import Path
import sys
import tarfile

sys.path.insert(0,str(Path(__file__).resolve().parents[3]))
from tools.build_support import digest, version_tuple


def archive_core(binary, path):
    info=tarfile.TarInfo("tailscaled")
    info.size=binary.stat().st_size
    info.mode=0o755
    if not 0<info.size<=128<<20:
        raise ValueError("Invalid core executable size")
    # Explicit metadata: independent of the build runner's clock, uid and gid.
    with path.open("wb") as out, gzip.GzipFile(filename="",mode="wb",fileobj=out,mtime=0) as gz, tarfile.open(fileobj=gz,mode="w|",format=tarfile.USTAR_FORMAT) as archive, binary.open("rb") as src:
        archive.addfile(info,src)
    if path.stat().st_size>64<<20:
        raise ValueError("Core archive exceeds updater limit")


def release(binary,directory,version,revision,commit):
    version_tuple(version)
    name=f"tailscale_{version}_abi1_r{revision}_arm64.tgz"
    path=directory/name
    archive_core(binary,path)
    sha=digest(path)
    (directory/"SHA256SUMS").write_bytes(f"{sha}  {name}\n".encode("ascii"))
    data={"version":version,"revision":revision,"size":path.stat().st_size,"sha256":sha,
          "tag":"core","longVersion":f"{version}-t{commit[:9]}","gitCommit":commit,"assets":{"arm64":name}}
    (directory/"latest.json").write_bytes((json.dumps(data,indent=2)+"\n").encode("utf-8"))
    return name


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("binary",type=Path);p.add_argument("directory",type=Path)
    p.add_argument("version");p.add_argument("revision",type=int);p.add_argument("commit")
    a=p.parse_args();print(release(a.binary,a.directory,a.version,a.revision,a.commit))
