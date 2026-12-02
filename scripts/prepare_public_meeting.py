#!/usr/bin/env python3
"""Explicit download of public Brazilian legislative audio for a 30-minute test.
No enrollment, biometric references or media publication. Source remains local.
"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import urllib.request
p=argparse.ArgumentParser(description=__doc__)
p.add_argument('--download',action='store_true',required=True);p.parse_args()
root=Path(__file__).resolve().parents[1]
url='https://www.divinopolis.mg.leg.br/institucional/audios/reunioes-ordinarias/ano-2025/maio/26o%20Reuniao%20Ordinaria%2013%20%20de%20maio%20de%202025.mp3'
original=root/'local/meeting-original.mp3';derived=root/'local/fixtures/meeting-ptbr-30min.mp3'
original.parent.mkdir(parents=True,exist_ok=True);derived.parent.mkdir(parents=True,exist_ok=True)
if not original.exists(): urllib.request.urlretrieve(url,original)
if not derived.exists(): subprocess.run(['ffmpeg','-nostdin','-v','error','-y','-ss','600','-i',str(original),'-t','1800','-ac','1','-ar','16000','-c:a','libmp3lame','-b:a','48k',str(derived)],check=True)
probe=json.loads(subprocess.check_output(['ffprobe','-v','error','-show_format','-of','json',str(derived)]))
assert float(probe['format']['duration'])>=1800
manifest={'schema':'ssak.public-meeting-fixture/1','source_url':url,'source_page':url+'/view','event':'26ª Reunião Ordinária, Câmara Municipal de Divinópolis, 13/05/2025','language':'pt-BR','source_interval_seconds':[600,2400],'transformation':'Continuous original speech; mono 16 kHz MP3 48 kbit/s. No looping or synthetic speech.','original_sha256':hashlib.sha256(original.read_bytes()).hexdigest(),'derived_sha256':hashlib.sha256(derived.read_bytes()).hexdigest(),'derived_bytes':derived.stat().st_size,'duration_seconds':float(probe['format']['duration']),'authorization_scope':'Publicly provided legislative recording, local transcription validation only; no biometric enrollment; media not committed.','ffmpeg_version':subprocess.check_output(['ffmpeg','-version'],text=True).splitlines()[0]}
(root/'docs/evidence/consolidation/meeting-source.json').write_text(json.dumps(manifest,ensure_ascii=False,indent=2)+'\n')
print(json.dumps({'status':'ready','duration_seconds':manifest['duration_seconds'],'bytes':derived.stat().st_size}))
