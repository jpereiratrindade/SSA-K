#!/usr/bin/env python3
"""Run a disposable real RRS-K + RRS-W, then register SSA-K outputs via RRS-W."""
import argparse,json,os,socket,subprocess,tempfile,time
from pathlib import Path
import httpx
p=argparse.ArgumentParser();p.add_argument('--rrsk',type=Path,required=True);p.add_argument('--rrsw',type=Path,required=True);a=p.parse_args()
root=Path(__file__).resolve().parents[1]
def port():
 with socket.socket() as s:s.bind(('127.0.0.1',0));return s.getsockname()[1]
def wait(url,p):
 for _ in range(150):
    try:
     if httpx.get(url,trust_env=False).status_code<500:return
    except httpx.TransportError:pass
    assert p.poll() is None,'Consumer exited';time.sleep(.05)
 raise RuntimeError('Consumer timeout')
procs=[]
with tempfile.TemporaryDirectory(prefix='ssak-rrsw-') as temp:
 try:
    temp=Path(temp);kp,wp=port(),port();store=temp/'store'
    subprocess.run([str(a.rrsk.resolve()),'init','--store',str(store)],check=True,stdout=subprocess.DEVNULL)
    k=subprocess.Popen([str(a.rrsk.resolve()),'serve','--store',str(store),'--host','127.0.0.1','--port',str(kp)],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL);procs.append(k);wait(f'http://127.0.0.1:{kp}/health',k)
    w=subprocess.Popen([str(a.rrsw.resolve()),'--port',str(wp),'--upstream',f'http://127.0.0.1:{kp}','--allow-ingest','--ingest-dir',str(temp/'ingest'),'--rrsk-bin',str(a.rrsk.resolve())],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL);procs.append(w);wait(f'http://127.0.0.1:{wp}/api/health',w)
    tid=json.loads((root/'docs/evidence/integration.json').read_text())['shared_transcript_id']
    common=[os.sys.executable,str(root/'examples/rrsw_consumer.py'),'--registered-by','SSA-K acceptance public fixtures','--rrsw-url',f'http://127.0.0.1:{wp}']
    subprocess.run(common+['--transcript',tid,'--out',str(temp/'individual')],check=True)
    subprocess.run(common+['--manifest',str(root/'local/batch-manifest.json'),'--out',str(temp/'collective')],check=True)
    listed=httpx.get(f'http://127.0.0.1:{wp}/workbench/transcripts',trust_env=False);listed.raise_for_status();records=listed.json()
    result={'status':'pass','rrsw_commit':'0dbfcba4f8c00274e0063981f3d3b8c0edea68f0','individual':json.loads((temp/'individual/manifest.json').read_text()),'collective':json.loads((temp/'collective/manifest.json').read_text()),'registered':records}
    (root/'docs/evidence/rrsw-consumer.json').write_text(json.dumps(result,ensure_ascii=False,indent=2)+'\n')
 finally:
    for child in reversed(procs):
     if child.poll() is None:child.terminate();child.wait(timeout=10)
