#!/usr/bin/env python3
"""Execute installed units in a disposable container systemd, never the host manager.
Requires an explicit local image with systemd and /opt/ssak-python dependencies.
"""
import argparse
import json
from pathlib import Path
import subprocess
import time
import uuid

p=argparse.ArgumentParser(description=__doc__)
p.add_argument('--image',required=True);p.add_argument('--package',type=Path,required=True)
p.add_argument('--model',type=Path,required=True);p.add_argument('--out',type=Path,required=True)
a=p.parse_args();root=Path(__file__).resolve().parents[1];name='ssak-systemd-'+uuid.uuid4().hex[:12]
model=a.model.resolve().relative_to(root)
logs=[]
def run(args, **kwargs):
    r=subprocess.run(args,check=True,capture_output=True,text=True,**kwargs)
    if r.stderr: logs.append(r.stderr)
    return r.stdout

def inside(*args): return run(['podman','exec',name,*map(str,args)])

result={'status':'running','host_services_modified':False}
a.out.parent.mkdir(parents=True,exist_ok=True)
try:
    run(['podman','run','--detach','--name',name,'--network=none','--systemd=always','--security-opt','label=disable','-v',str(a.package.resolve())+':/package:ro','-v',str(root)+':/work:ro','--entrypoint','/sbin/init',a.image])
    inside('cp','-a','/package','/opt/ssak')
    inside('cp','-a','/opt/ssak-python','/opt/ssak/share/ssak/venv')
    installed=json.loads(inside('python3','/work/scripts/install_runtime.py','--prefix','/opt/ssak','--config-dir','/test/config','--unit-dir','/etc/systemd/system','--data-dir','/test/data','--model','/work/'+str(model),'--import-dir','/work/local/fixtures','--venv','/opt/ssak/share/ssak/venv'))
    assert installed['python']=='/opt/ssak/share/ssak/venv/bin/python' and not installed['services_activated']
    inside('systemd-analyze','verify','/etc/systemd/system/ssakd.service','/etc/systemd/system/ssak-mcp.service')
    assert not logs, 'systemd verify emitted warnings: '+''.join(logs)
    inside('systemctl','daemon-reload');inside('systemctl','start','ssakd.service','ssak-mcp.service')
    for _ in range(100):
        try:
            health=json.loads(inside('/opt/ssak/share/ssak/venv/bin/python','-c','import httpx,pathlib; token=pathlib.Path("/test/data/token").read_text(); r=httpx.get("http://127.0.0.1:8788/v1/health",headers={"Authorization":"Bearer "+token});r.raise_for_status();print(r.text)'))
            assert health['readiness'];break
        except (subprocess.CalledProcessError,AssertionError): time.sleep(.1)
    else: raise RuntimeError('Installed daemon not ready')
    status=inside('systemctl','show','ssakd.service','ssak-mcp.service','--property=Id,ActiveState,SubState,ExecStart,EnvironmentFiles')
    assert status.count('ActiveState=active')==2 and '/opt/ssak/share/ssak/venv/bin/python' in status
    env=['podman','exec','--env','SSAK_DATA=/test/data','--env','SSAK_URL=http://127.0.0.1:8788',name]
    transcript=json.loads(run(env+['/opt/ssak/bin/ssak','transcribe','/work/local/fixtures/jfk.wav','--language','en','--wait'],timeout=300))
    assert transcript['segments']
    probe=json.loads(run(env+['/opt/ssak/share/ssak/venv/bin/python','/work/scripts/mcp_probe.py',transcript['transcript_id']],timeout=300))
    result.update(status='pass',installation=installed,health=health,systemd_status=status,mcp=probe,transcript_id=transcript['transcript_id'],digest=transcript['integrity'])
except Exception as e:
    result.update(status='failure',error=str(e))
    try: logs.append(inside('journalctl','-u','ssakd','-u','ssak-mcp','--no-pager','-n','30'))
    except Exception:pass
    raise
finally:
    subprocess.run(['podman','rm','--force',name],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    a.out.write_text(json.dumps(result,ensure_ascii=False,indent=2)+'\n')
    a.out.with_suffix('.log').write_text(''.join(logs))
print(json.dumps({'status':result['status'],'host_services_modified':False}))
