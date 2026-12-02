#!/usr/bin/env python3
"""Real track selection and cancellation at both sides of terminal commit."""
import json,os,subprocess,time
from pathlib import Path
import httpx
root=Path(__file__).resolve().parents[1];fixtures=root/'local/fixtures'
token=(Path(os.environ['SSAK_DATA'])/'token').read_text();c=httpx.Client(base_url=os.environ.get('SSAK_URL','http://127.0.0.1:8788'),headers={'Authorization':'Bearer '+token},trust_env=False,timeout=60)
def wait(j):
 start=time.monotonic()
 while j['state'] in ('queued','running','cancelling'):
    assert time.monotonic()-start<180
    time.sleep(.03);j=c.get('/v1/jobs/'+j['job_id']).json()
 return j
def upload(p):
 with p.open('rb') as f:r=c.post('/v1/media',files={'file':(p.name,f)})
 r.raise_for_status();return r.json()
video=fixtures/'two-tracks.mp4'
subprocess.run(['ffmpeg','-nostdin','-v','error','-y','-f','lavfi','-i','color=c=blue:s=160x120:r=5:d=24','-itsoffset','2','-i',str(fixtures/'jfk.wav'),'-itsoffset','4','-i',str(fixtures/'pt-0.wav'),'-map','0:v','-map','1:a','-map','2:a','-c:v','mpeg4','-c:a','aac',str(video)],check=True)
m=upload(video);assert len(m['audio_streams'])==2
j=wait(c.post('/v1/jobs',json={'media_id':m['media_id'],'language':'pt','audio_track':1}).json());assert j['state']=='completed',j
t=c.get('/v1/transcripts/'+j['transcript_id']).json();assert t['source']['audio_track']==1 and t['source']['audio_offset_ms']>=3900
assert min(s['start_ms'] for s in t['segments'])>=t['source']['audio_offset_ms']
report={'second_audio_track':{'status':'pass','track':1,'offset_ms':t['source']['audio_offset_ms'],'transcript_id':t['transcript_id']},'cancel_commit_race':[]}
m=upload(fixtures/'jfk.wav')
for delay in (0,2.8,5):
 j=c.post('/v1/jobs',json={'media_id':m['media_id'],'language':'en'}).json();time.sleep(delay)
 accepted=c.post('/v1/jobs/'+j['job_id']+'/cancel').json();final=wait(j)
 if accepted['state'] in ('cancelled','cancelling'):
    assert final['state']=='cancelled' and final['transcript_id'] is None
 else:
    assert accepted['state']==final['state']=='completed' and final['transcript_id']
    assert c.get('/v1/transcripts/'+final['transcript_id']).status_code==200
 report['cancel_commit_race'].append({'delay_seconds':delay,'accepted_state':accepted['state'],'final_state':final['state'],'transcript_id':final['transcript_id']})
(root/'docs/evidence/edge-cases.json').write_text(json.dumps(report,indent=2)+'\n');print(json.dumps(report,indent=2))
