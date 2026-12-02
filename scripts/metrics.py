#!/usr/bin/env python3
"""Measured CPU runs; reference text from public-domain inaugural address.
No WER/CER assigned without a human reference. No DER without speech annotation.
"""
import json,os,re,subprocess,time,unicodedata
from pathlib import Path
import httpx
root=Path(__file__).resolve().parents[1]
token=(Path(os.environ['SSAK_DATA'])/'token').read_text()
c=httpx.Client(base_url=os.environ.get('SSAK_URL','http://127.0.0.1:8788'),headers={'Authorization':'Bearer '+token},trust_env=False)
def norm(s):return re.sub(r'[^\w\s]','',unicodedata.normalize('NFC',s).lower()).split()
def distance(a,b):
 row=list(range(len(b)+1))
 for i,x in enumerate(a,1):
    new=[i]
    for j,y in enumerate(b,1):new.append(min(new[-1]+1,row[j]+1,row[j-1]+(x!=y)))
    row=new
 return row[-1]
reference='And so my fellow Americans ask not what your country can do for you ask what you can do for your country'
runs=[]
for label in ['first_fresh_worker','repeat_os_cache_fresh_worker']:
 start=time.monotonic()
 out=subprocess.check_output([str(root/'build/release/ssak'),'transcribe',str(root/'local/fixtures/jfk.wav'),'--language','en','--wait'],env=os.environ)
 t=json.loads(out);recognized=t['asr']['text'];ref=norm(reference);hyp=norm(recognized)
 rc=' '.join(ref);hc=' '.join(hyp)
 runs.append({'label':label,'transcript_id':t['transcript_id'],'elapsed_seconds':round(time.monotonic()-start,3),'duration_seconds':t['asr']['audio_seconds'],'engine':t['processing']['engine'],'model':t['processing']['model'],'device':'cpu','model_resident_between_jobs':False,'asr_rtf':t['asr']['realtime_factor'],'cold_model_load_seconds':t['asr']['cold_load_seconds'],'peak_worker_rss_kib':t['asr']['peak_rss_kib'],'wer':round(distance(ref,hyp)/len(ref),6),'cer':round(distance(rc,hc)/len(rc),6),'reference_words':len(ref),'reference_characters':len(rc)})
# Daemon's own idle RSS excludes inference and the thin SDK bridge.
import sqlite3
pids=subprocess.check_output(['pgrep','-f','^./build/release/ssakd --config local/ssak.json$'],text=True).split()
rss={}
for pid in pids:
 for line in Path('/proc',pid,'status').read_text().splitlines():
    if line.startswith(('VmRSS:','VmHWM:')):rss[line.split(':')[0]]=line.split(':')[1].strip()
report={'runs':runs,'daemon_idle':rss,'vram':{'status':'not_applicable','reason':'CPU profile; no GPU context requested'},'resident_warm_asr':{'status':'not_applicable','reason':'Cache residency is zero in this profile; repeated worker startup is measured explicitly'},'der':{'status':'not_run','reason':'No human speech-activity and overlap annotation for these fixtures'},'pt_wer_cer':{'status':'not_run','reason':'No independent human transcription for the Portuguese fixtures'},'reference_source':'https://www.jfklibrary.org/learn/about-jfk/historic-speeches/inaugural-address','reference_text':reference,'normalization':'Unicode NFC, lowercase, punctuation removed, whitespace collapsed; CER includes single spaces'}
(root/'docs/evidence/metrics.json').write_text(json.dumps(report,indent=2)+'\n');print(json.dumps(report,indent=2))
