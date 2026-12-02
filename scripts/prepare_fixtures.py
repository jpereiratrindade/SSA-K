#!/usr/bin/env python3
"""Explicit network fetch of public real speech. Never run at daemon startup.
CML-TTS: Frederico Oliveira et al., CEIA/UFG, CC BY 4.0.
Only ground_truth recordings, never YourTTS-generated speech.
"""
import hashlib,json,subprocess,urllib.request
from pathlib import Path
root=Path(__file__).resolve().parents[1];dest=root/'local/fixtures';dest.mkdir(parents=True,exist_ok=True)
urls={'jfk.wav':'https://raw.githubusercontent.com/ggml-org/whisper.cpp/v1.8.3/samples/jfk.wav'}
paths=['4067/4067_3313_000002_ground_truth.wav','4067/4067_3313_000033_ground_truth.wav','6549/6549_4739_000010-0002_ground_truth.wav','6549/6549_4739_000013_ground_truth.wav']
for i,p in enumerate(paths):urls[f'pt-{i}.wav']='https://raw.githubusercontent.com/freds0/CML-TTS-Dataset/main/audios_demo/portuguese/'+p
for name,url in urls.items():
 if not (dest/name).exists():urllib.request.urlretrieve(url,dest/name)
def ff(*args):subprocess.run(['ffmpeg','-nostdin','-v','error','-y',*map(str,args)],check=True)
args=[]
for i in range(4):args+=['-i',dest/f'pt-{i}.wav']
ff(*args,'-filter_complex','[0:a][1:a][2:a][3:a]concat=n=4:v=0:a=1[out]','-map','[out]','-ar','16000','-ac','1',dest/'two-voices.wav')
ff('-f','lavfi','-i','color=c=blue:s=160x120:r=10:d=15','-itsoffset','2','-i',dest/'jfk.wav','-map','0:v','-map','1:a','-c:v','mpeg4','-c:a','aac',dest/'delayed.mp4')
ff('-f','lavfi','-i','color=c=black:s=160x120:r=10:d=1','-an','-c:v','mpeg4',dest/'no-audio.mp4')
(dest/'invalid.mp3').write_bytes(b'invalid media')
manifest=[{'filename':p.name,'sha256':hashlib.sha256(p.read_bytes()).hexdigest(),'source':urls.get(p.name),'derived':p.name not in urls} for p in sorted(dest.iterdir()) if p.is_file() and not p.is_symlink()]
(root/'docs/evidence/fixtures.json').write_text(json.dumps(manifest,indent=2)+'\n')
print(json.dumps({'fixtures':len(manifest),'directory':str(dest)}))
