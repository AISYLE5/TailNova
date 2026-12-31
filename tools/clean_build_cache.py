"""List obsolete desktop seed/updater caches, or move them.

Keeps the current source-keyed cache and the previous newest complete cache
for each platform and architecture. Never touches release backups, Android
signing files, Go/toolchain caches, tests, or active build work.
"""
import argparse
import os
import re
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


def clean(destination=None, root=ROOT):
    if destination is not None:
        destination = Path(destination).resolve()
        if destination == root or root in destination.parents or destination.exists():
            raise ValueError("Choose a new backup directory outside the checkout")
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
            # before planning a move.
            resolved=path.resolve()
            if resolved.parent!=base.resolve() or resolved!=path.absolute() or not safe_tree(path):
                raise ValueError(f"Unsafe cache path: {path}")
            amount=sum(p.stat().st_size for p in path.rglob("*") if p.is_file())
            plans.append((path,amount))
    if destination is not None and plans:
        destination.mkdir(parents=True, exist_ok=False)
        for path, _ in plans:
            target = destination / path.relative_to(root)
            target.parent.mkdir(parents=True, exist_ok=True)
            if path.resolve() != path.absolute() or not safe_tree(path) or target.exists():
                raise ValueError(f"Cache changed before move: {path}")
            path.rename(target)
    for path,amount in plans:
        print(f"{'moved' if destination else 'would move'} {path.relative_to(root)} ({amount/(1024*1024):.1f} MiB)")
    print(f"{'Moved' if destination else 'Eligible'}: {sum(n for _,n in plans)/(1024*1024):.1f} MiB in {len(plans)} cache directories.")
    if not destination:
        print("Dry run; use --move-to PATH only while no packaging/build is running.")
    return plans


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--move-to",type=Path,help="Move listed obsolete caches (default: list only)")
    try:
        clean(parser.parse_args().move_to)
    except (OSError,ValueError,KeyError) as exc:
        parser.exit(1,f"Cache cleanup refused: {exc}\n")
