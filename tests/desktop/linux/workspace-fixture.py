"""Exercise the real workspace protocol, with no access to accounts, mounts or network."""
from fixture_support import load_taildrive, offline
d = load_taildrive()
import os,time
def state(kind=None,scope=None,permission=None):
    time.sleep(0.06)
    caps=None if os.getenv("TN_TEST_UNAVAILABLE") else set() if os.environ.get("TN_TEST_SETUP_ONLY") else {"drive:share","drive:access"}
    if permission and (caps is None or permission not in caps):raise ValueError("Denied")
    return "private","fixture",caps
d.checked_state=state
def listed(kind):
    items=[("photos","/home/demo/Pictures","demo"),("projects","/home/demo/Projects","demo")] if os.getenv("TN_TEST_FOLDERS_PREVIEW") else [("fixture","/demo/FixtureShare","user")]
    return {name:(path,who) for name,path,who in items}
d.list_shares=listed
d.shell=d.local_request=offline
if __name__=="__main__":d.main()
