"""List obsolete desktop seed/updater caches, or explicitly remove them.

Keeps the current source-keyed cache and the previous newest complete cache
for each platform and architecture. Never touches release backups, Android
signing files, Go/toolchain caches, tests, or active build work.
"""
import argparse
import os
import re
import shutil
import stat
import sys
from pathlib import Path

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from tools.desktop import core, updater

ROOT = Path(__file__).resolve().parents[1]
TARGETS = ("windows-amd64", "windows-arm64", "linux-amd64", "linux-arm64")


def regular(path):
    info = path.lstat()
    return not path.is_symlink() and not (getattr(info, "st_file_attributes", 0) &
        getattr(stat, "FILE_ATTRIBUTE_REPARSE_POINT", 0))


def safe_tree(path):
    # Do not follow junctions/symlinks or unexpected non-regular content.
    if not regular(path) or not path.is_dir():
        return False
    for base, dirs, files in os.walk(path, followlinks=False):
        for name in dirs + files:
            child=Path(base)/name
            if not regular(child) or (not child.is_dir() and not child.is_file()):
                return False
    return True


def obsolete(base, current, complete):
    if not base.exists():
        return []
    if not regular(base) or base.resolve()!=base.absolute():
        raise ValueError(f"Unexpected cache root: {base}")
    candidates=[]
    for entry in base.iterdir():
        if not re.fullmatch(r"[0-9a-f]{16}",entry.name) or not safe_tree(entry):
            continue
        candidates.append(entry)
    keep=set(current.values())
    for target,current_id in current.items():
        previous=[p for p in candidates if p.name!=current_id and complete(p/target,target)]
        if previous:
            keep.add(max(previous,key=lambda p:(p/target).stat().st_mtime_ns).name)
    # Preserve incomplete/foreign entries; a build might be in progress.
    return [p for p in candidates if p.name not in keep and list(p.iterdir()) and
            all(child.name in TARGETS and complete(child,child.name) for child in p.iterdir())]


def clean(apply=False, root=ROOT):
    build=root/"build"
    if not build.exists():
        return []
    if build.resolve()!=build.absolute() or not regular(build):
        raise ValueError(f"Unexpected build directory: {build}")
    plans=[]
    seed_current={target:core.cache_identity(target.split("-")[0])[1] for target in TARGETS}
    updater_current={target:updater.cache_identity() for target in TARGETS}
    seed_ok=lambda p,target: p.is_dir() and (p/"seed.json").is_file() and all((p/f).is_file() for f in core.names(target.split("-")[0]))
    updater_ok=lambda p,target: p.is_dir() and (p/("tailnova.exe" if target.startswith("windows") else "tailnova-update")).is_file()
    for base,current,complete in ((build/"seed-bin"/"desktop",seed_current,seed_ok),
                                  (build/"core-updater",updater_current,updater_ok)):
        for path in obsolete(base,current,complete):
            # Re-check the resolved absolute target and ownership immediately
            # before any recursive removal. No broad path or glob is removed.
            resolved=path.resolve()
            if resolved.parent!=base.resolve() or resolved!=path.absolute() or not safe_tree(path):
                raise ValueError(f"Unsafe cache path: {path}")
            amount=sum(p.stat().st_size for p in path.rglob("*") if p.is_file())
            plans.append((path,amount))
            if apply:
                shutil.rmtree(path)
    for path,amount in plans:
        print(f"{'removed' if apply else 'would remove'} {path.relative_to(root)} ({amount/(1024*1024):.1f} MiB)")
    print(f"{'Removed' if apply else 'Eligible'}: {sum(n for _,n in plans)/(1024*1024):.1f} MiB in {len(plans)} cache directories.")
    if not apply:
        print("Dry run; use --apply only while no packaging/build is running.")
    return plans


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--apply",action="store_true",help="Remove listed obsolete caches (default: list only)")
    try:
        clean(parser.parse_args().apply)
    except (OSError,ValueError,KeyError) as exc:
        parser.exit(1,f"Cache cleanup refused: {exc}\n")
