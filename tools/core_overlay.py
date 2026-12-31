"""Exact, ordered upstream core overlays shared by all builds."""
import json
from pathlib import Path


def overlay_files(source, profiles):
    """Apply ordered exact-text overlays in memory; reject upstream drift."""
    files = {}
    for profile in profiles:
        for name, edits in json.loads(profile.read_text("utf-8")).items():
            rel = Path(name)
            if rel.is_absolute() or rel.drive or ".." in rel.parts:
                raise ValueError(f"Invalid core overlay path: {name}")
            text = files[name] if name in files else (source / rel).read_text("utf-8")
            for old, new, count in edits:
                if not old or count <= 0 or text.count(old) != count:
                    raise ValueError(f"Review core overlay after upstream update: {profile.name}: {name}")
                text = text.replace(old, new)
            files[name] = text
    return files
