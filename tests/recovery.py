#!/usr/bin/env python3
"""Independent daemon restart, interrupted inference, restore and degraded engines."""
import json,os,shutil,signal,socket,subprocess,tempfile,time
from pathlib import Path
import httpx
root=Path(__file__).resolve().parents[1]
config=json.loads((root/'local/ssak.json').read_text())
report=json.loads((root/'docs/evidence/integration.json').read_text())
backup=report['backup']['detail']['name'];tid=report['shared_transcript_id']
results={}
def port():
    with socket.socket() as s:s.bind(('127.0.0.1',0));return s.getsockname()[1]
with tempfile.TemporaryDirectory(prefix='ssak-recovery-') as temp:
    dest=Path(temp)/'restored';shutil.copytree(Path(config['data_dir'])/'backups'/backup,dest)
    cfg={**config,'data_dir':str(dest),'port':port()}
    cfg_path=Path(temp)/'config.json'
    procs=[]
    def start():
        cfg_path.write_text(json.dumps(cfg));p=subprocess.Popen([str(root/'build/release/ssakd'),'--config',str(cfg_path)],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL);procs.append(p)
        cli=httpx.Client(base_url=f'http://127.0.0.1:{cfg["port"]}',headers={'Authorization':'Bearer test-alice-token'},trust_env=False,timeout=30)
        # Backups intentionally do not contain tokens; provision restore credential.
        for _ in range(100):
            try:
                if cli.get('/v1/health').status_code==200:return p,cli
            except httpx.TransportError:pass
            assert p.poll() is None,'Daemon exited during restore'
            time.sleep(.05)
        raise RuntimeError('Daemon readiness timeout')
    def stop(p):p.terminate();p.wait(timeout=10)
    try:
        p,c=start()
        # Reuse local owner by reading the newly provisioned token.
        c.headers['Authorization']='Bearer '+(dest/'token').read_text()
        t=c.get('/v1/transcripts/'+tid);assert t.status_code==200,t.text
        assert c.get(f'/v1/transcripts/{tid}/verify').json()['status']=='intact'
        assert c.get(f'/v1/transcripts/{tid}?version=-1').json()['selected_review']['version']==1
        results['restore_new_directory']={'status':'pass','transcript_id':tid,'digest':t.json()['integrity']['content_sha256']}
        mid=t.json()['source']['media_id']
        j=c.post('/v1/jobs',json={'media_id':mid,'language':'pt'}).json()
        for _ in range(100):
            j=c.get('/v1/jobs/'+j['job_id']).json()
            if j['state']=='running':break
            time.sleep(.02)
        assert j['state']=='running';p.kill();p.wait()
        p,c=start();c.headers['Authorization']='Bearer '+(dest/'token').read_text()
        recovered=c.get('/v1/jobs/'+j['job_id']).json();assert recovered['state']=='failed' and recovered['error']['code']=='INTERRUPTED'
        results['interrupted_job']={'status':'pass','job_id':j['job_id'],'state':recovered['state'],'code':recovered['error']['code']}
        assert c.get(f'/v1/transcripts/{tid}/verify').json()['status']=='intact'
        # Explicit retry is related to the interrupted job.
        retry=c.post('/v1/jobs/'+j['job_id']+'/retry').json();assert retry['request']['retry_of']==j['job_id']
        c.post('/v1/jobs/'+retry['job_id']+'/cancel');stop(p)
        cfg['model']=str(Path(temp)/'missing-model');p,c=start();c.headers['Authorization']='Bearer '+(dest/'token').read_text()
        assert c.get('/v1/health').json()['readiness'] is False
        r=c.post('/v1/jobs',json={'media_id':mid,'language':'pt'});assert r.status_code==503 and r.json()['code']=='MODEL_UNAVAILABLE';stop(p)
        results['missing_model']={'status':'pass','code':r.json()['code']}
        cfg['model']=config['model'];cfg['worker']=str(Path(temp)/'missing-worker.py');p,c=start();c.headers['Authorization']='Bearer '+(dest/'token').read_text()
        j=c.post('/v1/jobs',json={'media_id':mid,'language':'pt'}).json()
        for _ in range(100):
            j=c.get('/v1/jobs/'+j['job_id']).json()
            if j['state'] in ('failed','completed'):break
            time.sleep(.05)
        assert j['state']=='failed' and j['transcript_id'] is None,j
        results['worker_failure']={'status':'pass','code':j['error']['code']};stop(p)
    finally:
        for p in procs:
            if p.poll() is None:p.kill();p.wait()
(root/'docs/evidence/recovery.json').write_text(json.dumps(results,indent=2)+'\n')
print(json.dumps(results,indent=2))
