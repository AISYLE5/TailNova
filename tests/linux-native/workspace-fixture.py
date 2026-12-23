"""Exercise the real workspace protocol, with no access to accounts, mounts or network."""
from importlib.util import module_from_spec, spec_from_file_location
from pathlib import Path
spec=spec_from_file_location("drive",Path(__file__).resolve().parents[2]/"desktop/linux/taildrive.py")
d=module_from_spec(spec);spec.loader.exec_module(d)
d.backend=lambda:"private"
d.identity=lambda kind:"fixture"
d.capabilities=lambda *args:{"drive:share","drive:access"}
def drive(kind,cmd,*args,**kw):
    assert cmd=="list"
    return "name            path              as\n------------    --------------    ----\nfixture         /demo/FixtureShare    user"
d.drive=drive
def offline(*a,**kw):raise AssertionError("External calls must not be used by this fixture")
d.shell=offline
if __name__=="__main__":d.main()
