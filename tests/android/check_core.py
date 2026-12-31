"""Validate an Android ARM64 core release and optional packaged/seed copies."""
import argparse
import gzip
import hashlib
import io
import json
from pathlib import Path
import re
import struct
import tarfile
from zipfile import BadZipFile, ZipFile
import zlib


MAX_BINARY = 128 * 1024 * 1024
MAX_ARCHIVE = MAX_BINARY + 1024 * 1024
MAX_METADATA = 16 * 1024
CORE_ENTRY = "tailscale/bin/tailscaled-arm64"
CORE_FEED_PATH = b"/main/feeds/android-core-update.json"
CORE_RELEASE_PATH = b"/releases/download/core/"
LINKER = b"/system/bin/linker64\0"
VERSION = r"(?:0|[1-9][0-9]*)(?:\.(?:0|[1-9][0-9]*)){2,3}"
ELF_HEADER = struct.Struct("<16sHHIQQQIHHHHHH")
PROGRAM_HEADER = struct.Struct("<IIQQQQQQ")


def read_bounded(path, limit):
    with path.open("rb") as stream:
        data = stream.read(limit + 1)
    if len(data) > limit:
        raise ValueError(f"Oversized file: {path}")
    return data


def unique_object(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f"Duplicate JSON field: {key}")
        result[key] = value
    return result


def metadata(directory, asset_name=None):
    if asset_name is not None and not re.fullmatch(r"tailscale_[0-9.]+_abi1_r[1-9][0-9]{0,5}_arm64\.tgz", asset_name):
        raise ValueError("Invalid Android core release filename")
    path = directory / (asset_name + ".json" if asset_name else "latest.json")
    data = json.loads(read_bounded(path, MAX_METADATA),
                      object_pairs_hook=unique_object)
    if not isinstance(data, dict) or set(data) != {"version", "tag", "longVersion", "gitCommit", "assets", "revision", "size", "sha256"}:
        raise ValueError("Unexpected core metadata fields")
    version, commit = data["version"], data["gitCommit"]
    if not isinstance(version, str) or not re.fullmatch(VERSION, version):
        raise ValueError("Invalid core version")
    if not isinstance(commit, str) or not re.fullmatch(r"[0-9a-f]{40}", commit):
        raise ValueError("Invalid core gitCommit")
    long_version = f"{version}-t{commit[:9]}"
    rev=data["revision"]
    if type(rev) is not int or not 1<=rev<=999999 or type(data["size"]) is not int or not 0<data["size"]<=64<<20 or not re.fullmatch(r"[a-f0-9]{64}",data["sha256"]): raise ValueError("Invalid revision or digest metadata")
    asset = f"tailscale_{version}_abi1_r{rev}_arm64.tgz"
    if data["tag"] != "core" or data["longVersion"] != long_version:
        raise ValueError("Core tag/longVersion does not match version and gitCommit")
    if data["assets"] != {"arm64": asset}:
        raise ValueError("Unexpected core assets")
    if asset_name and asset_name != asset:
        raise ValueError("Core filename differs from metadata")
    return asset, long_version, data


def check_android_elf(data, label):
    if len(data) < ELF_HEADER.size:
        raise ValueError(f"Truncated ELF: {label}")
    ident, kind, machine, version, entry, phoff, _, _, ehsize, phsize, phnum, *_ = ELF_HEADER.unpack_from(data)
    # EI_CLASS=ELFCLASS64, EI_DATA=ELFDATA2LSB, EI_VERSION=EV_CURRENT,
    # e_type=ET_EXEC/ET_DYN, e_machine=EM_AARCH64, e_version=EV_CURRENT.
    if (ident[:7] != b"\x7fELF\x02\x01\x01" or kind not in (2, 3) or machine != 183
            or version != 1 or ehsize != ELF_HEADER.size or phsize != PROGRAM_HEADER.size
            or phnum == 0 or phoff < ehsize or phoff + phnum * phsize > len(data)):
        raise ValueError(f"Not a valid ARM64 little-endian executable ELF: {label}")
    interpreters = []
    executable_entry = False
    for i in range(phnum):
        ptype, flags, offset, address, _, size, memory_size, _ = PROGRAM_HEADER.unpack_from(data, phoff + i * phsize)
        if ptype == 1:  # PT_LOAD
            if size > memory_size or offset + size > len(data):
                raise ValueError(f"Invalid ELF load segment: {label}")
            if flags & 1 and address <= entry < address + size:
                executable_entry = True
        if ptype == 3:  # PT_INTERP
            if size != len(LINKER) or offset + size > len(data):
                raise ValueError(f"Invalid Android ELF interpreter: {label}")
            interpreters.append(data[offset:offset + size])
    if not executable_entry:
        raise ValueError(f"Missing executable ELF entry point: {label}")
    if interpreters != [LINKER]:
        raise ValueError(f"Unexpected Android ELF interpreter: {label}")


def read_core_archive(compressed):
    # Limit the entire uncompressed tar before parsing: even an oversized
    # PAX/long-name header cannot cause unbounded decompression or allocation.
    with gzip.GzipFile(fileobj=io.BytesIO(compressed)) as stream:
        raw = stream.read(MAX_ARCHIVE + 1)
    if len(raw) > MAX_ARCHIVE:
        raise ValueError("Oversized core tar")
    with tarfile.open(fileobj=io.BytesIO(raw), mode="r:") as archive:
        member = archive.next()
        if (member is None or member.name != "tailscaled"
                or member.type not in (tarfile.REGTYPE, tarfile.AREGTYPE)
                or member.mode & 0o111 == 0 or not 0 < member.size <= MAX_BINARY
                or member.offset != 0 or member.offset_data != tarfile.BLOCKSIZE
                or member.pax_headers or member.sparse is not None):
            raise ValueError("Core tar must contain one ordinary executable tailscaled")
        end = member.offset_data + (member.size + 511) // 512 * 512
        # Require a complete tar end marker and only zero block padding after
        # the sole member. Reject ignored members after a tar end marker too.
        if len(raw) < end + 1024 or len(raw) % 512 or any(raw[end:]):
            raise ValueError("Unexpected core tar entries or trailing data")
        if archive.next() is not None:
            raise ValueError("Unexpected extra core tar member")
        with archive.extractfile(member) as stream:
            data = stream.read(member.size + 1)
        if len(data) != member.size:
            raise ValueError("Truncated core tar member")
        return data


def module_core(path):
    with ZipFile(path) as archive:
        matches = [item for item in archive.infolist() if item.filename == CORE_ENTRY]
        if len(matches) != 1 or matches[0].is_dir() or not 0 < matches[0].file_size <= MAX_BINARY:
            raise ValueError("Full module must contain exactly one bounded core binary")
        with archive.open(matches[0]) as stream:
            data = stream.read(MAX_BINARY + 1)
        if len(data) != matches[0].file_size:
            raise ValueError("Truncated module core")
        return data


def check(directory, module=None, seed=None, asset_name=None):
    asset, long_version, meta = metadata(directory, asset_name)
    manifest = read_bounded(directory / (asset + ".sha256" if asset_name else "SHA256SUMS"), MAX_METADATA).decode("ascii")
    match = re.fullmatch(r"([0-9a-f]{64})  " + re.escape(asset) + r"\n?", manifest)
    if match is None:
        raise ValueError("Expected a single SHA256SUMS entry for the arm64 asset")
    compressed = read_bounded(directory / asset, MAX_ARCHIVE)
    if hashlib.sha256(compressed).hexdigest() != match[1] or meta["sha256"]!=match[1] or meta["size"]!=len(compressed):
        raise ValueError("Core archive SHA256 mismatch")
    binary = read_core_archive(compressed)
    check_android_elf(binary, "tailscaled")
    if not re.search(rb"TailNova-ABI-1(?![0-9])", binary) or long_version.encode("ascii") not in binary:
        raise ValueError("Core ABI or embedded longVersion mismatch")
    if re.search(rb"TN[0-9]+ health", binary) or any(token in binary for token in (
        b"tailscale.com/feature/tailnova.inspectHealth", b"tailscale.com/feature/tailnova.(*healthCache).")):
        raise ValueError("Obsolete custom Android health code in core")
    if CORE_FEED_PATH not in binary:
        raise ValueError("Core does not use the current Android update feed")
    if CORE_RELEASE_PATH not in binary:
        raise ValueError("Core does not use the permanent core Release")
    if module is not None and module_core(module) != binary:
        raise ValueError("Full module core differs from release core")
    if seed is not None and read_bounded(seed, MAX_BINARY) != binary:
        raise ValueError("Seed core differs from release core")
    print(f"{asset}: {long_version}, core SHA256 {hashlib.sha256(binary).hexdigest()}")
    print("PASS check_core")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dist_dir", type=Path)
    parser.add_argument("--module", type=Path)
    parser.add_argument("--seed", type=Path)
    parser.add_argument("--asset", help="Check a release TGZ and its .json and .sha256 sidecars")
    args = parser.parse_args()
    try:
        check(args.dist_dir, args.module, args.seed, args.asset)
    except (OSError, EOFError, ValueError, tarfile.TarError, BadZipFile, zlib.error) as exc:
        parser.exit(1, f"FAIL check_core: {exc}\n")


if __name__ == "__main__":
    main()
