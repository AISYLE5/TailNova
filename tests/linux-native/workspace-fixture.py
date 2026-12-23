"""Exercise the real workspace protocol, with no access to accounts, mounts or network."""
from importlib.util import module_from_spec, spec_from_file_location
from pathlib import Path
spec=spec_from_file_location("drive",Path(__file__).resolve().parents[2]/"desktop/linux/taildrive.py")
d=module_from_spec(spec);spec.loader.exec_module(d)
d.backend=lambda:"private"
d.identity=lambda kind:"fixture"
import os
d.capabilities=lambda *args:set() if os.environ.get("TN_TEST_SETUP_ONLY") else {"drive:share","drive:access"}
def drive(kind,cmd,*args,**kw):
    assert cmd=="list"
    items=[("photos","/home/demo/Pictures","demo"),("projects","/home/demo/Projects","demo")] if os.getenv("TN_TEST_FOLDERS_PREVIEW") else [("fixture","/demo/FixtureShare","user")]
    name=max(len(x[0]) for x in items);path=max(len(x[1]) for x in items)
    fmt=lambda a,b,c:f"{a:<{name}}    {b:<{path}}    {c}"
    return "\n".join([fmt("name","path","as"),fmt("-"*name,"-"*path,"----"),*[fmt(*x) for x in items]])
d.drive=drive
def offline(*a,**kw):raise AssertionError("External calls must not be used by this fixture")
d.shell=offline
if __name__=="__main__":d.main()
