#!/usr/bin/env python3
"""Compare the same local weights and audio, including an optional one-model warm run.
Uses a new ROCm container; does not connect to Sister-Studio or transfer media.
"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import time

p=argparse.ArgumentParser(description=__doc__)
p.add_argument('--image',required=True);p.add_argument('--model',type=Path,required=True)
p.add_argument('--media',type=Path,required=True);p.add_argument('--out',type=Path,required=True)
a=p.parse_args();root=Path(__file__).resolve().parents[1]
model=a.model.resolve().relative_to(root);media=a.media.resolve().relative_to(root)
local=root/'local/hardware-benchmark';local.mkdir(parents=True,exist_ok=True)
image=json.loads(subprocess.check_output(['podman','image','inspect',a.image]))[0]['Id']
profiles=[]
for device,precision in [('cpu','float32'),('cuda:0','float32'),('cuda:0','float16')]:
    name=device.replace(':','-')+'-'+precision
    request={'schema':'ssak.inference/1','audio_path':'/work/'+str(media),'model':'/work/'+str(model),'language':'pt','device':device,'precision':precision,'threads':4}
    req=local/(name+'.json');req.write_text(json.dumps(request))
    start=time.monotonic()
    with (local/(name+'.log')).open('w') as err:
        raw=subprocess.check_output(['podman','run','--rm','--network=none','--device','/dev/kfd','--device','/dev/dri','--security-opt','label=disable','-v',str(root)+':/work:ro','--entrypoint','python',image,'/work/adapters/asr_worker.py','--request','/work/'+str(req.relative_to(root)),'--benchmark-repeats','2'],stderr=err,timeout=1800)
    (local/(name+'-raw.json')).write_bytes(raw)
    runs=json.loads(raw)['runs'];metrics=[]
    for r in runs:
        metrics.append({k:v for k,v in r.items() if k not in ('text','chunks')})
        metrics[-1]['recognized_text_sha256']=hashlib.sha256(r['text'].encode()).hexdigest()
        metrics[-1]['timed_chunks']=len(r['chunks'])
    profiles.append({'device':device,'precision':precision,'container_wall_seconds':round(time.monotonic()-start,3),'runs':metrics})
result={'schema':'ssak.hardware-comparison/1','status':'pass','image_id':image,'media_sha256':hashlib.sha256(a.media.read_bytes()).hexdigest(),'profiles':profiles,'notes':['Same audio, weights, engine, threads and runtime; GPU float32 isolates the device change.','Warm runs retain one model only within the explicit benchmark process. Production workers remain isolated per job.','Two runs per profile; shared workstation, no exclusive GPU reservation; no statistical or WER claim.']}
a.out.parent.mkdir(parents=True,exist_ok=True);a.out.write_text(json.dumps(result,ensure_ascii=False,indent=2)+'\n')
print(json.dumps({'status':'pass','profiles':len(profiles)}))
