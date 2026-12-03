#!/usr/bin/env python3
"""Explicit CI-only download, then actual CPU inference and both MCP transports."""
import asyncio,json,os,socket,subprocess,sys,tempfile,time
from pathlib import Path
import httpx
import jsonschema
from huggingface_hub import snapshot_download
root=Path(__file__).resolve().parents[1]
def port():
 with socket.socket() as s:s.bind(('127.0.0.1',0));return s.getsockname()[1]
if os.environ.get('SSAK_CI_SKIP_PREPARE_FIXTURES') != '1':
 subprocess.run([sys.executable,str(root/'scripts/prepare_fixtures.py')],check=True)
# Download is an explicit CI setup step, never a runtime fallback.
model=os.environ.get('SSAK_CI_MODEL_PATH') or snapshot_download('Systran/faster-whisper-tiny',revision=os.environ.get('SSAK_CI_MODEL_REVISION','d90ca5fe260221311c53c58e660288d3deb8d356'))
with tempfile.TemporaryDirectory(prefix='ssak-ci-') as temp:
 temp=Path(temp);rest,mcp=port(),port();data=temp/'data';config={'data_dir':str(data),'import_dir':str(root/'local/fixtures'),'worker':str(root/'adapters/asr_worker.py'),'python':sys.executable,'model':model,'port':rest,'mcp_port':mcp,'device':'cpu','precision':'int8','threads':2}
 (temp/'config.json').write_text(json.dumps(config));env={**os.environ,'SSAK_DATA':str(data),'SSAK_URL':f'http://127.0.0.1:{rest}','SSAK_MCP_PORT':str(mcp),'SSAK_MCP_ALLOWED_HOST':f'127.0.0.1:{rest}'}
 procs=[]
 try:
    d=subprocess.Popen([str(root/'build/release/ssakd'),'--config',str(temp/'config.json')],env=env);procs.append(d)
    for _ in range(300):
     if d.poll() is not None:raise RuntimeError('Daemon exited')
     if (data/'token').exists():
      token=(data/'token').read_text()
      try:
       if httpx.get(env['SSAK_URL']+'/v1/health',headers={'Authorization':'Bearer '+token},trust_env=False).status_code==200:break
      except httpx.TransportError:pass
     time.sleep(.1)
    bridge=subprocess.Popen([sys.executable,str(root/'interfaces/mcp/bridge.py'),'--http'],env=env);procs.append(bridge)
    time.sleep(.5)
    out=subprocess.check_output([str(root/'build/release/ssak'),'transcribe',str(root/'local/fixtures/jfk.wav'),'--language','en','--wait'],env=env)
    t=json.loads(out);assert t['segments'] and t['processing']['device']=='cpu'
    jsonschema.validate(t,json.loads((root/'contracts/transcript-1.schema.json').read_text()))
    assert t['processing']['threads']==2 and t['processing']['precision']=='int8'
    with httpx.Client(base_url=env['SSAK_URL'],headers={'Authorization':'Bearer '+token},trust_env=False) as client:
     text=client.get('/v1/transcripts/'+t['transcript_id']+'/export?format=txt');text.raise_for_status()
     assert text.json()['content']==t['asr']['text']
     handoff=client.get('/v1/transcripts/'+t['transcript_id']+'/export?format=handoff');handoff.raise_for_status()
     projection=json.loads(handoff.json()['content'])
     jsonschema.validate(projection,json.loads((root/'contracts/rrsw-handoff-1.schema.json').read_text()))
     assert projection['source']['sha256']==t['source']['sha256']
     assert not projection['media_included'] and not projection['biometric_references_included']
     assert len(projection['segments'])==len(t['segments'])
    subprocess.run([sys.executable,str(root/'tests/metadata.py')],env={**env,'SSAK_TOKEN':token,'SSAK_TRANSCRIPT':t['transcript_id']},check=True)
    result=subprocess.check_output([sys.executable,str(root/'scripts/mcp_probe.py'),t['transcript_id']],env=env)
    Path(os.environ.get('SSAK_CI_EVIDENCE_PATH',str(root/'docs/evidence/ci-smoke.json'))).write_bytes(result)
 finally:
    for p in reversed(procs):
     if p.poll() is None:p.terminate();p.wait(timeout=15)
