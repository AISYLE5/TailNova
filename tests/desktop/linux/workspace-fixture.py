"""Exercise the real workspace protocol, with no access to accounts, mounts or network."""
from fixture_support import load_taildrive, offline
d = load_taildrive()
import os,time,json
from pathlib import Path
def state(scope=None,permission=None):
    time.sleep(0.06)
    caps=None if os.getenv("TN_TEST_UNAVAILABLE") else set() if os.environ.get("TN_TEST_SETUP_ONLY") else {"drive:share","drive:access"}
    if os.getenv("TN_TEST_CAPABILITY") in ("share","access"):
        caps={"drive:"+os.environ["TN_TEST_CAPABILITY"]}
    if permission and (caps is None or permission not in caps):raise ValueError("Denied")
    if scope is not None and scope!="42:fixture":raise ValueError("Account changed")
    return "42:fixture",caps
d.checked_state=state
items={} if os.getenv("TN_TEST_EMPTY_SHARES") else {
    name:(path,who) for name,path,who in (
        [("photos","/home/demo/Pictures","demo"),("projects","/home/demo/Projects/2026/Shared material/a deliberately long folder path for wrapping","demo")]
        if os.getenv("TN_TEST_FOLDERS_PREVIEW") else [("fixture","/demo/FixtureShare","user")]
    )
}
def listed():return dict(items)
def request(method,path,body=None,expected=200,limit=4096):
    # Isolated in-memory publication records. Never modify a local folder or contact LocalAPI.
    assert path==d.SHARES_PATH
    if method=="DELETE":
        assert expected==204
        del items[body.decode()]
    elif method=="PUT":
        assert expected==201
        row=json.loads(body)
        assert row["name"] not in items
        items[row["name"]]=(row["path"],"user")
    elif method=="POST":
        assert expected==204
        old,new=json.loads(body)
        assert new not in items
        items[new]=items.pop(old)
    else:raise AssertionError("Unexpected method")
    return b""
if os.getenv("TN_TEST_ISOLATED_GTK"):
    # GTK test only: replace the actual system picker with a known isolated folder;
    # the add/rename forms and real helper mutation checks still execute unchanged.
    directory=Path.home()/"selected share"
    directory.mkdir(exist_ok=True)
    (directory/"keep.txt").write_text("keep",encoding="utf-8")
    if not os.getenv("TN_TEST_NATIVE_PICKER"):d.choose_directory=lambda:str(directory)
d.list_shares=listed
d.shell=offline
d.local_request=request
if __name__=="__main__":d.main()
