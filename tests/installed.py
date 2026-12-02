#!/usr/bin/env python3
import json,os,socket,subprocess,tempfile,time
from pathlib import Path
import httpx
root=Path(__file__).resolve().parents[1];prefix=Path(os.sys.argv[1]).resolve();base=json.loads((root/'local/ssak.json').read_text());p=None
with tempfile.TemporaryDirectory(prefix='ssak-installed-') as tmp:
 tmp=Path(tmp)
 with socket.socket() as s:s.bind(('127.0.0.1',0));port=s.getsockname()[1]
 config={**base,'data_dir':str(tmp/'data'),'port':port,'worker':str(prefix/'share/ssak/adapters/asr_worker.py'),'helpers':str(prefix/'bin')};(tmp/'config.json').write_text(json.dumps(config))
 env={**os.environ,'SSAK_URL':f'http://127.0.0.1:{port}','SSAK_DATA':str(tmp/'data')}
 start=time.monotonic()
 try:
    p=subprocess.Popen([str(prefix/'bin/ssakd'),'--config',str(tmp/'config.json')],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    for _ in range(300):
     assert p.poll() is None,'Installed service exited'
     token_file=tmp/'data/token'
     if token_file.exists():
      try:
       if httpx.get(env['SSAK_URL']+'/v1/health',headers={'Authorization':'Bearer '+token_file.read_text()},trust_env=False).status_code==200:break
      except httpx.TransportError:pass
     time.sleep(.05)
    startup=time.monotonic()-start
    doctor=json.loads(subprocess.check_output([str(prefix/'bin/ssak'),'doctor'],env=env));assert doctor['readiness']
    t=json.loads(subprocess.check_output([str(prefix/'bin/ssak'),'transcribe',str(root/'local/fixtures/jfk.wav'),'--language','en','--diarize','--wait'],env=env));assert t['segments'] and t['speaker_analysis']
    report={'status':'pass','installed_prefix':'local/install','startup_seconds':round(startup,3),'doctor':doctor,'transcript_id':t['transcript_id'],'digest':t['integrity']['content_sha256'],'studio_services_used':False}
    (root/'docs/evidence/installed.json').write_text(json.dumps(report,indent=2)+'\n');print(json.dumps(report,indent=2))
 finally:
    if p and p.poll() is None:p.terminate();p.wait(timeout=15)
