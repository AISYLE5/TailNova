"""Test the two paste operations against the shape of the default HuJSON editor, offline."""
import json
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[2]
RES = ROOT / "android/app/src/main/res"
DEFAULT = """// Default network policy; existing rules are not tutorial material.
{
    // "groups": {"group:example": ["alice@example.com"]},
    "grants": [
        // Allow all network connections.
        {"src":["*"],"dst":["*"],"ip":["*"]},
    ],
    "ssh": [
        {"action":"accept","src":["autogroup:member"],"dst":["autogroup:self"],"users":["autogroup:nonroot","root"]},
    ],
}
"""


def unique(pairs):
    result = dict(pairs)
    assert len(result) == len(pairs), "duplicate object key"
    return result


def parse(fixture):
    # Only the two HuJSON features in this known fixture: whole-line comments and trailing commas.
    clean = re.sub(r"(?m)^\s*//[^\n]*", "", fixture)
    return json.loads(re.sub(r",\s*([}\]])", r"\1", clean), object_pairs_hook=unique)


def main():
    original = parse(DEFAULT)
    blocks = []
    for loc in ("raw", "raw-b+zh+Hans"):
        text = (RES / loc / "taildrive_setup.md").read_text("utf8")
        fragments = re.findall(r"```jsonc\n(.*?)\n```", text, re.S)
        assert len(fragments) == 2 and all(x.endswith(",") for x in fragments)
        blocks.append(fragments)
        attrs, grant = fragments
        user = "reader@example.com"
        fixture = DEFAULT.replace('"grants": [', attrs + '\n"grants": [\n' + grant)
        policy = parse(fixture.replace("you@example.com", user))
        device_rule = {"target": [user], "attr": ["drive:share", "drive:access"]}
        assert policy["nodeAttrs"] == [device_rule]
        assert policy["ssh"] == original["ssh"]
        assert policy["grants"][1:] == original["grants"]
        assert policy["grants"][0] == {"src": [user], "dst": ["autogroup:self"],
            "app": {"tailscale.com/cap/drive": [{"shares": ["docs"], "access": "ro"}]}}
        existing = {"target": ["tag:example"], "attr": ["funnel"]}
        old = DEFAULT.replace('"grants": [','"nodeAttrs": [' + json.dumps(existing) + '],\n"grants": [')
        obj = attrs.split("[", 1)[1].rsplit("]", 1)[0].strip()
        merged = old.replace('"nodeAttrs": [','"nodeAttrs": [' + obj + ',').replace("you@example.com",user)
        assert parse(merged)["nodeAttrs"] == [device_rule, existing]
    assert blocks[0] == blocks[1], "localized snippets differ"
    print("PASS offline tutorial: insert and merge without replacing network or SSH rules")


if __name__ == "__main__":
    main()
