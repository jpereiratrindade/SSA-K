#!/usr/bin/env python3
"""Real-media integration against a running daemon. No inference mocks."""
import concurrent.futures
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time
import httpx
root = Path(__file__).resolve().parents[1]
data = Path(os.environ['SSAK_DATA'])
fixtures = root/'local/fixtures'
token = (data/'token').read_text()
base = os.environ.get('SSAK_URL','http://127.0.0.1:8788')
c = httpx.Client(base_url=base, headers={'Authorization':'Bearer '+token}, trust_env=False, timeout=60)
results = {}
def call(method,path,expected=200,**kw):
    r=c.request(method,path,**kw)
    assert r.status_code == expected, (path,r.status_code,r.text)
    return r.json()
def wait(j):
    start=time.monotonic()
    while j['state'] in ('queued','running','cancelling'):
        assert time.monotonic()-start < 180, j
        time.sleep(.1)
        j=call('GET','/v1/jobs/'+j['job_id'])
    return j
def upload(name):
    with (fixtures/name).open('rb') as f:
        return call('POST','/v1/media', files={'file':(name,f,'application/octet-stream')})
def ok(name,detail=True):
    results[name]={'status':'pass','detail':detail}

health=call('GET','/v1/health'); assert health['readiness'];ok('health',health)
pt=upload('two-voices.wav')
j=call('POST','/v1/jobs',202,json={'media_id':pt['media_id'],'language':'pt','diarization':True,'expected_speakers':2})
j=wait(j);assert j['state']=='completed',j
t=call('GET','/v1/transcripts/'+j['transcript_id']);tid=t['transcript_id'];digest=t['integrity']['content_sha256'];assert t['segments']
assert len(t['speaker_analysis']['diarization']['clusters'])==2
ok('real_pt_two_speakers',{'transcript_id':tid,'digest':digest,'segments':len(t['segments']),'asr_metrics':{k:t['asr'][k] for k in ['transcription_seconds','cold_load_seconds','realtime_factor','peak_rss_kib']}})
for fmt in ('json','txt','srt','vtt'):
    e=call('GET',f'/v1/transcripts/{tid}/export?format={fmt}')
    assert e['content'] and hashlib.sha256(e['content'].encode()).hexdigest()==e['content_sha256']
    if fmt=='json':assert json.loads(e['content'])['integrity']['content_sha256']==digest
    elif fmt=='vtt':assert e['content'].startswith('WEBVTT\n')
    elif fmt=='srt':assert ' --> ' in e['content']
ok('exports')
cli=json.loads(subprocess.check_output([str(root/'build/release/ssak'),'transcripts','get',tid],env=os.environ))
assert cli['transcript_id']==tid and cli['integrity']['content_sha256']==digest
ok('cli_rest_same_identity',{'transcript_id':tid,'digest':digest})
v=upload('delayed.mp4');jv=wait(call('POST','/v1/jobs',202,json={'media_id':v['media_id'],'language':'en','audio_track':0}));assert jv['state']=='completed',jv
tv=call('GET','/v1/transcripts/'+jv['transcript_id']);assert tv['source']['audio_offset_ms']>=1900
assert all(s['start_ms']>=tv['source']['audio_offset_ms'] and s['end_ms']<=tv['source']['duration_ms'] for s in tv['segments'])
ok('video_offset',{'offset_ms':tv['source']['audio_offset_ms'],'transcript_id':tv['transcript_id']})
for file,status,code in [('no-audio.mp4',422,'NO_AUDIO'),('invalid.mp3',415,'INVALID_MEDIA')]:
    r=c.post('/v1/media',content=(fixtures/file).read_bytes());assert r.status_code==status and r.json()['code']==code
ok('invalid_and_silent_video')
r=call('POST','/v1/jobs',400,json={'media_id':pt['media_id'],'audio_track':88});assert r['code']=='VALIDATION'
# Simultaneous requests must resolve to one persisted job.
req={'media_id':pt['media_id'],'language':'pt','idempotency_key':'concurrent-'+os.urandom(8).hex()}
with concurrent.futures.ThreadPoolExecutor(max_workers=8) as pool:
    js=list(pool.map(lambda _:call('POST','/v1/jobs',202,json=req),range(8)))
assert len({x['job_id'] for x in js})==1
bad={**req,'language':'en'};r=call('POST','/v1/jobs',409,json=bad);assert r['code']=='IDEMPOTENCY_CONFLICT'
ok('concurrent_idempotency',{'job_id':js[0]['job_id'],'requests':8})
review={'base_version':0,'changes':[{'segment_id':t['segments'][0]['segment_id'],'text':'Revisão humana de teste.'}]}
with concurrent.futures.ThreadPoolExecutor(max_workers=2) as pool:
    rs=list(pool.map(lambda _:c.post('/v1/transcripts/'+tid+'/reviews',json=review),range(2)))
assert sorted(r.status_code for r in rs)==[200,409]
original=call('GET','/v1/transcripts/'+tid);assert original==t
selected=call('GET',f'/v1/transcripts/{tid}?version=-1');assert selected['segments'][0]['text']=='Revisão humana de teste.'
ok('concurrent_review_original_immutable')
assert call('GET',f'/v1/transcripts/{tid}/verify')['status']=='intact'
artifact=data/'objects'/f'{tid}.json';original_bytes=artifact.read_bytes();artifact.write_bytes(original_bytes+b' ')
assert call('GET',f'/v1/transcripts/{tid}/verify')['checks']['artifact']=='divergent';artifact.write_bytes(original_bytes)
source=data/'objects'/pt['media_id'];source.rename(source.with_suffix('.away'))
assert call('GET',f'/v1/transcripts/{tid}/verify')['status']=='unavailable';source.with_suffix('.away').rename(source)
ok('integrity_tamper_and_missing_source')
# ACL and common errors. Tokens below are test-only credentials configured locally.
alice=httpx.Client(base_url=base,headers={'Authorization':'Bearer test-alice-token'},trust_env=False)
bob=httpx.Client(base_url=base,headers={'Authorization':'Bearer test-bob-token'},trust_env=False)
assert bob.get('/v1/transcripts/'+tid).status_code==404
assert c.get('/v1/health',headers={'Authorization':'Bearer bad'}).status_code==401
assert c.get('/v1/health',headers={'Origin':'https://evil.example'}).status_code==403
assert c.get('/v1/health',headers={'Host':'evil.example'}).status_code==403
for name in ['../secret','/etc/passwd','sub/file']:
    assert c.post('/v1/media/import',json={'filename':name}).status_code==403
link=fixtures/'symlink.wav'
link.unlink(missing_ok=True);link.symlink_to(fixtures/'jfk.wav')
assert c.post('/v1/media/import',json={'filename':link.name}).status_code==403
link.unlink()
assert bob.post('/v1/backups',json={'name':'denied'}).status_code==403
assert c.post('/v1/references',json={'media_id':pt['media_id'],'start_ms':0,'end_ms':3000,'label':'x','purpose':'test','consent':False}).status_code==400
assert c.delete('/v1/media/'+pt['media_id']).status_code==409
ok('security_acl_import_host_origin_consent')
# queued and running cancellation use real pending work.
wait(js[0])
jrun=call('POST','/v1/jobs',202,json={'media_id':pt['media_id'],'language':'pt'})
for _ in range(100):
    if call('GET','/v1/jobs/'+jrun['job_id'])['state']=='running':break
    time.sleep(.02)
jqueue=call('POST','/v1/jobs',202,json={'media_id':pt['media_id'],'language':'pt'})
assert call('POST','/v1/jobs/'+jqueue['job_id']+'/cancel')['state']=='cancelled'
assert call('POST','/v1/jobs/'+jrun['job_id']+'/cancel')['state']=='cancelling'
assert wait(jrun)['state']=='cancelled';assert wait(jqueue)['state']=='cancelled'
assert call('GET','/v1/jobs/'+jrun['job_id'])['transcript_id'] is None
ok('queued_running_cancellation')
# Reanalysis consumes immutable ASR, creates a new transcript with separate groups.
jr=wait(call('POST',f'/v1/transcripts/{tid}/reanalyze',202,json={'expected_speakers':2}));assert jr['state']=='completed',jr
tr=call('GET','/v1/transcripts/'+jr['transcript_id']);assert tr['processing']['asr_reused'] and tr['parent_transcript_id']==tid
ok('reanalyze_without_asr',{'new_transcript_id':tr['transcript_id']})
# Batch manifest survives as a file; intentionally invalid media remains explicit.
batch=root/'local/batch-fixtures';batch.mkdir(exist_ok=True)
for name in ['jfk.wav','invalid.mp3']:shutil.copy2(fixtures/name,batch/name)
manifest=root/'local/batch-manifest.json'
r=subprocess.run([str(root/'build/release/ssak'),'batch','transcribe',str(batch),'--language','en','--wait','--manifest',str(manifest)],env=os.environ,capture_output=True,text=True)
assert r.returncode==2,r.stderr
bm=json.loads(manifest.read_text());assert bm['partial_failure'] and len(bm['items'])==2 and any(x.get('transcript_id') for x in bm['items'])
ok('batch_partial_manifest',{'manifest':'local/batch-manifest.json','statuses':[x['status'] for x in bm['items']]})
backup='integration-'+os.urandom(4).hex();assert call('POST','/v1/backups',json={'name':backup})['complete']
ok('backup',{'name':backup,'transcript_id':tid})
results['shared_transcript_id']=tid
(root/'docs/evidence/integration.json').write_text(json.dumps(results,indent=2,ensure_ascii=False)+'\n')
print(json.dumps(results,indent=2,ensure_ascii=False))
