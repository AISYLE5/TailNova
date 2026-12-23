"""Verify Android's manifest entry points survived shrinking under their runtime names."""
import struct
import xml.etree.ElementTree as ET


def class_descriptors(blob):
    # Use class_defs, not a substring search: a missing class may still be referenced.
    if not blob.startswith(b"dex\n"):
        raise ValueError("Invalid packaged DEX header")

    def u32(pos):
        return struct.unpack_from("<I", blob, pos)[0]

    strings, types = u32(60), u32(68)
    count, defs = u32(96), u32(100)
    for i in range(count):
        idx = u32(strings + 4 * u32(types + 4 * u32(defs + 32 * i)))
        while blob[idx] & 128:
            idx += 1
        idx += 1
        yield blob[idx:blob.index(0, idx)]


def verify_manifest_classes(manifest, dexes):
    root = ET.fromstring(manifest)
    package = root.attrib["package"]
    ns = "{http://schemas.android.com/apk/res/android}"
    classes = {name for dex in dexes for name in class_descriptors(dex)}
    components = {"application", "activity", "provider", "service", "receiver"}
    for node in root.iter():
        if node.tag not in components and node.tag != "activity-alias":
            continue
        name = node.get(ns + ("targetActivity" if node.tag == "activity-alias" else "name"))
        if not name:
            continue
        full = package + name if name.startswith(".") else name
        if "." not in full:
            full = package + "." + full
        if full.startswith("android."):
            continue
        if ("L" + full.replace(".", "/") + ";").encode() not in classes:
            raise ValueError("Missing manifest class in packaged DEX: " + full)
