#!/usr/bin/env python3
"""Export the real RRS-W registration contract; optionally POST to an explicit destination.
Verified against RRS-Workbench 0dbfcba, src/research.cpp:1635 register_transcript.
No direct RRS-K calls. Handles an individual transcript or persistent batch manifest.
"""
import argparse,json,os
from pathlib import Path
import httpx
p=argparse.ArgumentParser();g=p.add_mutually_exclusive_group(required=True)
g.add_argument('--transcript');g.add_argument('--manifest',type=Path)
p.add_argument('--registered-by',required=True);p.add_argument('--rrsw-url');p.add_argument('--out',type=Path,required=True)
a=p.parse_args();token=os.environ.get('SSAK_TOKEN') or (Path(os.environ['SSAK_DATA'])/'token').read_text()
ids=[a.transcript] if a.transcript else [x['transcript_id'] for x in json.loads(a.manifest.read_text())['items'] if x.get('transcript_id')]
a.out.mkdir(parents=True,exist_ok=True);items=[]
with httpx.Client(base_url=os.environ.get('SSAK_URL','http://127.0.0.1:8788'),headers={'Authorization':'Bearer '+token},trust_env=False,timeout=60) as c:
 for tid in ids:
    r=c.get('/v1/transcripts/'+tid+'/export?format=txt');r.raise_for_status();e=r.json()
    payload={'filename':tid+'.txt','text_utf8':e['content'],'registered_by':a.registered_by}
    (a.out/(tid+'.json')).write_text(json.dumps(payload,ensure_ascii=False,indent=2))
    record={'transcript_id':tid,'source_digest':e['digest'],'text_sha256':e['content_sha256'],'payload':tid+'.json'}
    if a.rrsw_url:
        rr=httpx.post(a.rrsw_url.rstrip('/')+'/workbench/transcripts',json=payload,trust_env=False,timeout=60)
        rr.raise_for_status();record['rrsw_response']=rr.json()
    items.append(record)
(a.out/'manifest.json').write_text(json.dumps({'schema':'ssak.rrsw-handoff/1','items':items},ensure_ascii=False,indent=2))
print(json.dumps({'items':len(items),'posted':bool(a.rrsw_url),'output':str(a.out)}))
