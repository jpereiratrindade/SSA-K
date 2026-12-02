#!/usr/bin/env python3
"""Negative limits and unknown integrity profiles against isolated real daemons."""
import json,os,socket,subprocess,tempfile,time,sqlite3,shutil
from pathlib import Path
import httpx
root=Path(__file__).resolve().parents[1];original=json.load(open(root/'local/ssak.json'));report={}
with tempfile.TemporaryDirectory(prefix='ssak-limits-') as temp:
 temp=Path(temp);config={**original,'data_dir':str(temp/'data'),'max_owner_bytes':1,'max_jobs_hour':1};p=None
 def start():
    global p
    with socket.socket() as s:s.bind(('127.0.0.1',0));config['port']=s.getsockname()[1]
    (temp/'config.json').write_text(json.dumps(config));p=subprocess.Popen([str(root/'build/release/ssakd'),'--config',str(temp/'config.json')],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    for _ in range(300):
     assert p.poll() is None,'Daemon exited'
     token=Path(config['data_dir'])/'token'
     if token.exists():
      c=httpx.Client(base_url=f'http://127.0.0.1:{config["port"]}',headers={'Authorization':'Bearer '+token.read_text()},trust_env=False,timeout=60)
      try:
       if c.get('/v1/health').status_code==200:return c
      except httpx.TransportError:pass
      c.close()
     time.sleep(.05)
    raise RuntimeError('Startup timeout')
 def stop():
    p.terminate();p.wait(timeout=15)
 def upload(c):
    with (root/'local/fixtures/jfk.wav').open('rb') as f:return c.post('/v1/media',files={'file':('jfk.wav',f)})
 try:
    c=start();r=upload(c);assert r.status_code==429 and r.json()['code']=='OWNER_QUOTA';report['owner_storage_quota']='pass';stop();c.close()
    config.update(max_owner_bytes=1024**3,max_media_bytes=1024);c=start();r=upload(c);assert r.status_code==413,r.text
    assert c.get('/v1/health').status_code==200
    report['stream_upload_limit']='pass';stop();c.close()
    config['max_media_bytes']=50*1024**2;c=start();r=upload(c);r.raise_for_status();mid=r.json()['media_id']
    first=c.post('/v1/jobs',json={'media_id':mid,'language':'en','idempotency_key':'limited'});assert first.status_code==202
    second=c.post('/v1/jobs',json={'media_id':mid,'language':'en'});assert second.status_code==429 and second.json()['code']=='PROCESSING_WINDOW'
    repeat=c.post('/v1/jobs',json={'media_id':mid,'language':'en','idempotency_key':'limited'});assert repeat.status_code==202 and repeat.json()['job_id']==first.json()['job_id']
    c.post('/v1/jobs/'+first.json()['job_id']+'/cancel');report['hourly_processing_limit_and_idempotency']='pass';stop();c.close()
    integration=json.load(open(root/'docs/evidence/integration.json'));backup=integration['backup']['detail']['name'];tid=integration['shared_transcript_id']
    restored=temp/'restored';shutil.copytree(Path(original['data_dir'])/'backups'/backup,restored);db=sqlite3.connect(restored/'ssak.sqlite');row=db.execute("SELECT payload FROM records WHERE kind='transcript' AND id=?",(tid,)).fetchone();t=json.loads(row[0]);t['integrity']['profile']='unknown';db.execute("UPDATE records SET payload=? WHERE kind='transcript' AND id=?",(json.dumps(t,separators=(',',':'),ensure_ascii=False),tid));db.commit();db.close()
    config['data_dir']=str(restored);c=start();assert c.get('/v1/transcripts/'+tid+'/verify').json()['status']=='not_verifiable';report['unknown_profile']='pass';stop();c.close()
 finally:
    if p and p.poll() is None:p.kill();p.wait()
(root/'docs/evidence/resource-limits.json').write_text(json.dumps(report,indent=2)+'\n');print(json.dumps(report,indent=2))
