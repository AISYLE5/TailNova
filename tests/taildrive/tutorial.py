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
        {"action":"check","src":["autogroup:member"],"dst":["autogroup:self"],"users":["autogroup:nonroot","root"]},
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
    # The two raw objects are shared by Android and the native desktop builds.
    node = (RES / "raw/taildrive_node.txt").read_text("utf8").strip()
    rule = (RES / "raw/taildrive_grant.txt").read_text("utf8").strip()
    field, entry, grant = '"nodeAttrs": [\n' + node + '\n],', node + ',', rule + ','
    policy = parse(DEFAULT.replace('"grants": [',field + '\n"grants": [\n' + grant))
    attrs = {"target": ["*"], "attr": ["drive:share", "drive:access"]}
    assert policy["nodeAttrs"] == [attrs]
    assert policy["ssh"] == original["ssh"]
    assert policy["grants"][1:] == original["grants"]
    assert policy["grants"][0] == {"src": ["*"], "dst": ["*"],
        "app": {"tailscale.com/cap/drive": [{"shares": ["*"], "access": "rw"}]}}
    other = {"target": ["tag:sample"], "attr": ["funnel"]}
    old = DEFAULT.replace('"grants": [','"nodeAttrs": [' + json.dumps(other) + '],\n"grants": [')
    existing = parse(old.replace('"nodeAttrs": [','"nodeAttrs": [' + entry))
    assert existing["nodeAttrs"] == [attrs,other]
    assert existing["ssh"] == original["ssh"] and existing["grants"] == original["grants"]
    # Exact structure of the single selectable document, including the original policy.
    indent=lambda s:"    "+s.replace("\n","\n    ")
    newfield='  "nodeAttrs": [\n'+indent(node)+'\n  ],'
    newrule=indent(rule)+','
    tail=(RES/"raw/taildrive_context.txt").read_text("utf8").rstrip("\r\n")
    text="\n".join(("{",newfield,'  "grants": [',newrule,tail))
    joined=json.loads(text,object_pairs_hook=unique)
    assert joined==policy and joined["grants"][1:]==original["grants"] and joined["ssh"]==original["ssh"]
    assert "you@example.com" not in text and "share_name" not in text and all('"ssh"' not in s for s in (newfield,newrule))
    print("PASS one valid JSON policy, two exact insertions, original network and SSH rules preserved")



if __name__ == "__main__":
    main()
