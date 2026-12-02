#!/usr/bin/env python3
"""Real, isolated consolidation checks. Explicit local config/media, no downloads.
Own processes are terminated; existing services and original data are untouched.
"""
import argparse
import hashlib
import importlib.util
import json
import os
import re
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import time
import httpx
import jsonschema

p = argparse.ArgumentParser(description=__doc__)
p.add_argument('--config', type=Path, required=True)
p.add_argument('--long-media', type=Path)
p.add_argument('--diarization-check', action='store_true', help='Use configured real native diarization helper')
p.add_argument('--rrsk', type=Path); p.add_argument('--rrsw', type=Path)
p.add_argument('--out', type=Path, required=True)
a = p.parse_args()
root = Path(__file__).resolve().parents[1]

def port():
    with socket.socket() as s:
        s.bind(('127.0.0.1', 0)); return s.getsockname()[1]

def wait_server(url, child, headers=None):
    for _ in range(600):
        assert child.poll() is None, 'Isolated service exited'
        try:
            if httpx.get(url, headers=headers, trust_env=False, timeout=2).status_code < 500: return
        except httpx.TransportError: pass
        time.sleep(.1)
    raise TimeoutError(url)

result = {'schema': 'ssak.consolidation/1', 'status': 'running', 'checks': {}, 'source_fingerprints': {str(f):hashlib.sha256((root/f).read_bytes()).hexdigest() for f in [Path('src/core.cpp'),Path('src/exports.cpp'),Path('adapters/asr_worker.py'),Path('examples/rrsw_consumer.py')]}}
procs = []
a.out.parent.mkdir(parents=True, exist_ok=True)
with tempfile.TemporaryDirectory(prefix='ssak-consolidation-') as temp:
    temp = Path(temp)
    log = a.out.with_suffix('.processes.log').open('w')
    try:
        cfg = json.loads(a.config.read_text()); cfg['data_dir'] = str(temp / 'data'); cfg['port'] = port(); cfg['mcp_port'] = port()
        cfg['credentials'] = {}  # only the fresh local credential, never a published test token
        (temp / 'config.json').write_text(json.dumps(cfg))
        env = {**os.environ, 'SSAK_DATA': cfg['data_dir'], 'SSAK_URL': f"http://127.0.0.1:{cfg['port']}"}
        daemon = subprocess.Popen([str(root / 'build/release/ssakd'), '--config', str(temp / 'config.json')], stdout=log, stderr=log); procs.append(daemon)
        for _ in range(600):
            assert daemon.poll() is None
            if (temp / 'data/token').exists(): break
            time.sleep(.1)
        token = (temp / 'data/token').read_text()
        wait_server(env['SSAK_URL'] + '/v1/health', daemon, {'Authorization': 'Bearer ' + token})
        with httpx.Client(base_url=env['SSAK_URL'], headers={'Authorization': 'Bearer ' + token}, trust_env=False, timeout=60) as c:
            def call(method, path, **kw):
                r = c.request(method, path, **kw); r.raise_for_status(); return r.json()
            def transcribe(path, language):
                start = time.monotonic()
                raw = subprocess.check_output([str(root / 'build/release/ssak'), 'transcribe', str(path.resolve()), '--language', language, '--wait'], env=env, timeout=cfg.get('deadline_seconds', 1800)+60, stderr=log)
                t = json.loads(raw); assert t['segments'] and t['asr']['text']
                jsonschema.validate(t, json.loads((root/'contracts/transcript-1.schema.json').read_text()))
                return t, round(time.monotonic() - start, 3)
            def evidence(t, elapsed):
                return {'transcript_id': t['transcript_id'], 'source': {k: t['source'][k] for k in ('media_id','sha256','normalized_sha256','duration_ms')},
                    'digest': t['integrity'], 'segments': len(t['segments']), 'processing': t['processing'], 'wall_seconds': elapsed,
                    'asr_metrics': {k: t['asr'][k] for k in ('transcription_seconds','cold_load_seconds','realtime_factor','peak_rss_kib')}, 'recognized_text_sha256': hashlib.sha256(t['asr']['text'].encode()).hexdigest()}
            t, elapsed = transcribe(root / 'local/fixtures/two-voices.wav', 'pt')
            tid = t['transcript_id']; original = json.dumps(t, sort_keys=True)
            result['checks']['real_portuguese'] = evidence(t, elapsed)
            exports = {}
            for fmt in ('txt','srt','vtt','json','handoff'):
                e = call('GET', f'/v1/transcripts/{tid}/export', params={'format': fmt})
                assert hashlib.sha256(e['content'].encode()).hexdigest() == e['content_sha256']
                exports[fmt] = {'sha256': e['content_sha256'], 'bytes': len(e['content'].encode()), 'warnings': e['warnings']}
                if fmt == 'txt': assert e['content'] == t['asr']['text'], 'Recognized words changed'
                if fmt == 'handoff':
                    h = json.loads(e['content']); jsonschema.validate(h, json.loads((root/'contracts/rrsw-handoff-1.schema.json').read_text())); assert not h['media_included'] and not h['biometric_references_included']
                    assert 'filename' not in h['source'] and 'asr' not in h and 'speaker_analysis' not in h
                    for seg in h['segments']:
                        if seg['utf8_byte_start'] is not None:
                            assert h['text_utf8'].encode()[seg['utf8_byte_start']:seg['utf8_byte_end']].decode() == seg['text']
            result['checks']['exports'] = exports
            if a.diarization_check:
                job=call('POST','/v1/jobs',json={'media_id':t['source']['media_id'],'language':'pt','diarization':True,'expected_speakers':2})
                started=time.monotonic()
                while job['state'] in ('queued','running'):
                    assert time.monotonic()-started<300
                    time.sleep(.1);job=call('GET','/v1/jobs/'+job['job_id'])
                assert job['state']=='completed',job
                diar=call('GET','/v1/transcripts/'+job['transcript_id'])
                text=call('GET','/v1/transcripts/'+job['transcript_id']+'/export',params={'format':'txt'})
                if '[Voz ' not in text['content']:
                    (root/'local/diar-export-debug.json').write_text(json.dumps(diar,ensure_ascii=False,indent=2))
                assert '[Voz ' in text['content'],text['warnings']
                plain=re.sub(r'\[Voz [^\]]*\] ', '', text['content'])
                assert ' '.join(plain.split())==' '.join(diar['asr']['text'].split()),'Diarized export lost words'
                assert len(diar['speaker_analysis']['diarization']['clusters'])==2
                result['checks']['real_diarized_export']={'status':'pass','transcript_id':diar['transcript_id'],'clusters':2,'segments':len(diar['segments']),'txt_sha256':text['content_sha256'],'speaker_labels_present':True,'recognized_words_preserved':True,'warnings':text['warnings']}

            # Review text only: no claim of real human identity without authorized references.
            call('POST', f'/v1/transcripts/{tid}/reviews', json={'base_version': 0, 'reason': 'Isolated export regression', 'changes': [{'segment_id': t['segments'][0]['segment_id'], 'text': 'REVISÃO DE TESTE'}]})
            latest = call('GET', f'/v1/transcripts/{tid}/export', params={'format':'txt','version':-1})
            assert latest['selected_version'] == 1 and 'REVISÃO DE TESTE' in latest['content']
            assert json.dumps(call('GET', f'/v1/transcripts/{tid}'), sort_keys=True) == original
            assert call('GET', f'/v1/transcripts/{tid}/verify')['status'] == 'intact'
            result['checks']['immutable_review'] = {'status':'pass','resolved_version':1,'original_digest':t['integrity']}
            video, seconds = transcribe(root / 'local/fixtures/recorded-video.mkv', 'en')
            result['checks']['real_recorded_video'] = evidence(video, seconds)
            # Official MCP SDK stdio + HTTP, fresh isolated ports.
            mcp_env = {**env, 'SSAK_MCP_PORT':str(cfg['mcp_port']), 'SSAK_MCP_ALLOWED_HOST':f"127.0.0.1:{cfg['port']}"}
            bridge = subprocess.Popen([sys.executable, str(root/'interfaces/mcp/bridge.py'), '--http'], env=mcp_env, stdout=log, stderr=log); procs.append(bridge)
            time.sleep(1)
            probe = subprocess.check_output([sys.executable, str(root/'scripts/mcp_probe.py'), tid], env=mcp_env, stderr=log, timeout=90)
            result['checks']['mcp'] = json.loads(probe)
            if a.rrsk and a.rrsw:
                kp, wp = port(), port(); store = temp / 'rrsk'
                subprocess.run([str(a.rrsk.resolve()),'init','--store',str(store)],check=True,stdout=log,stderr=log)
                k = subprocess.Popen([str(a.rrsk.resolve()),'serve','--store',str(store),'--host','127.0.0.1','--port',str(kp)],stdout=log,stderr=log);procs.append(k)
                wait_server(f'http://127.0.0.1:{kp}/health',k)
                w = subprocess.Popen([str(a.rrsw.resolve()),'--port',str(wp),'--upstream',f'http://127.0.0.1:{kp}','--allow-ingest','--ingest-dir',str(temp/'ingest'),'--rrsk-bin',str(a.rrsk.resolve())],stdout=log,stderr=log);procs.append(w)
                wait_server(f'http://127.0.0.1:{wp}/api/health',w)
                common=[sys.executable,str(root/'examples/rrsw_consumer.py'),'--registered-by','SSA-K isolated public-fixture validation','--rrsw-url',f'http://127.0.0.1:{wp}']
                subprocess.run(common+['--transcript',tid,'--version','-1','--out',str(temp/'individual')],env=env,check=True,stdout=log,stderr=log)
                manifest=temp/'batch.json';manifest.write_text(json.dumps({'items':[{'transcript_id':tid},{'transcript_id':video['transcript_id']}]}))
                subprocess.run(common+['--manifest',str(manifest),'--out',str(temp/'collective')],env=env,check=True,stdout=log,stderr=log)
                result['checks']['rrsw']={'status':'pass','rrsw_binary_sha256':hashlib.sha256(a.rrsw.read_bytes()).hexdigest(),'rrsk_binary_sha256':hashlib.sha256(a.rrsk.read_bytes()).hexdigest(),'individual':json.loads((temp/'individual/manifest.json').read_text()),'collective':json.loads((temp/'collective/manifest.json').read_text())}
            if a.long_media:
                print('Starting long real meeting', flush=True)
                long, seconds = transcribe(a.long_media, 'pt-BR')
                assert long['source']['duration_ms'] >= 1800000
                txt = call('GET', f"/v1/transcripts/{long['transcript_id']}/export",params={'format':'txt'})
                assert txt['content'] == long['asr']['text']
                assert call('GET',f"/v1/transcripts/{long['transcript_id']}/verify")['status']=='intact'
                result['checks']['long_ptbr_meeting'] = evidence(long,seconds)
            result['status']='pass'
    except Exception as e:
        result['status']='failure';result['error']=str(e)
        raise
    finally:
        for child in reversed(procs):
            if child.poll() is None: child.terminate(); child.wait(timeout=20)
        log.close();a.out.write_text(json.dumps(result,ensure_ascii=False,indent=2)+'\n')
print(json.dumps({'status':result['status'],'checks':list(result['checks'])}))
