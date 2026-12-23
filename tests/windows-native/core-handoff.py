"""Run the production Windows supervisor with an isolated worker, not real SCM mutations."""
import json,os,shutil,subprocess as sp,tempfile
from pathlib import Path
root=Path(__file__).resolve().parents[2]
go=os.environ.get('GO') or shutil.which('go') or str(root/'build/toolchain/go/bin/go.exe')
lock=json.loads((root/'feeds/desktop-core.json').read_text('utf8'))
env=dict(os.environ,GOWORK='off',GOTOOLCHAIN='local',GOPROXY='off')
module=json.loads(sp.check_output([go,'mod','download','-json','tailscale.com@v'+lock['version']],env=env))
assert module['Sum']==lock['moduleSum']
base=root/'build/work/tests';base.mkdir(parents=True,exist_ok=True)
with tempfile.TemporaryDirectory(prefix='core-handoff-',dir=base) as tmp:
    t=Path(tmp)
    files=[shutil.copyfile(src,t/src.name) for src in (root/'desktop/windows/core-priority.go',Path(__file__).with_name('priority-windows_test.go'))]
    sp.run([go,'test','-mod=readonly','-count=1','-timeout=15s','-v',*files],cwd=module['Dir'],env=env,check=True)
