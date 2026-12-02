#!/usr/bin/env python3
"""Actual embedding inference with explicitly synthetic references.
This tests the pipeline, NOT human identity accuracy or consent of real people.
"""
import json,os,subprocess,time
from pathlib import Path
import httpx
root=Path(__file__).resolve().parents[1];dest=root/'local/fixtures'
text='Esta gravação foi criada por síntese de voz para testar o sistema local. A transcrição preserva as palavras e os tempos. O teste não representa uma pessoa real nem comprova identidade humana.'
for voice,name in [('pt-br+m1','synth-a.wav'),('pt-br+f3','synth-b.wav')]:subprocess.run(['espeak-ng','-v',voice,'-s','120','-w',str(dest/name),text],check=True)
subprocess.run(['ffmpeg','-nostdin','-v','error','-y','-i',str(dest/'synth-a.wav'),'-i',str(dest/'synth-b.wav'),'-filter_complex','[0:a][1:a]concat=n=2:v=0:a=1[out]','-map','[out]','-ar','16000','-ac','1',str(dest/'synthetic-identity.wav')],check=True)
probe=json.loads(subprocess.check_output(['ffprobe','-v','error','-show_format','-of','json',str(dest/'synth-a.wav')]))
offset=round(float(probe['format']['duration'])*1000)
token=(Path(os.environ['SSAK_DATA'])/'token').read_text();c=httpx.Client(base_url=os.environ.get('SSAK_URL','http://127.0.0.1:8788'),headers={'Authorization':'Bearer '+token},trust_env=False,timeout=60)
with (dest/'synthetic-identity.wav').open('rb') as f:r=c.post('/v1/media',files={'file':('synthetic-identity.wav',f)})
r.raise_for_status();mid=r.json()['media_id'];refs=[]
for label,shift in [('synthetic-a',0),('synthetic-b',offset)]:
 for start in [500,5500]:
    r=c.post('/v1/references',json={'media_id':mid,'start_ms':shift+start,'end_ms':shift+start+4000,'label':label,'consent':True,'purpose':'Synthetic inference regression; no real person'})
    r.raise_for_status();refs.append(r.json()['reference_id'])
r=c.post('/v1/jobs',json={'media_id':mid,'language':'pt','diarization':True,'identification':True,'expected_speakers':2,'reference_ids':refs});r.raise_for_status();j=r.json();start=time.monotonic()
while j['state'] in ('queued','running','cancelling'):
 assert time.monotonic()-start<180
 time.sleep(.1);j=c.get('/v1/jobs/'+j['job_id']).json()
assert j['state']=='completed',j
t=c.get('/v1/transcripts/'+j['transcript_id']).json();assert t['speaker_analysis']['reference_identification']
assert all('reference_id' in ref for ref in t['speaker_analysis']['confirmed_references'])
assert all('identity_suggestion' in seg for seg in t['segments'])
assert '"embedding":' not in json.dumps(t)
assert c.delete('/v1/references/'+refs[0]).status_code==409
review=c.post('/v1/transcripts/'+t['transcript_id']+'/reviews',json={'base_version':0,'changes':[{'segment_id':t['segments'][0]['segment_id'],'identity_confirmation':{'label':'synthetic-a','status':'confirmed'}}]});review.raise_for_status()
selected=c.get('/v1/transcripts/'+t['transcript_id']+'?version=-1').json()
assert selected['segments'][0]['identity_confirmation']['author']=='local'
assert c.get('/v1/transcripts/'+t['transcript_id']).json()==t
assert c.get('/v1/transcripts/'+t['transcript_id']+'/verify').json()['status']=='intact'
report={'status':'pass','fixture':'synthetic, no real persons','human_identity_acceptance':False,'transcript_id':t['transcript_id'],'reference_count':len(refs),'matching':t['speaker_analysis']['reference_identification'],'review_separate':True,'deletion_dependency_protected':True}
(root/'docs/evidence/identity-synthetic.json').write_text(json.dumps(report,indent=2)+'\n');print(json.dumps(report,indent=2))
