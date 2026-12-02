#!/usr/bin/env python3
"""Explicit public-domain camera footage, JFK Library USG-17 (1961).
Fetch only a 12-second clip, then delay its recorded audio by two seconds.
"""
import argparse,hashlib,json,subprocess
from pathlib import Path
p=argparse.ArgumentParser();p.add_argument('--download',action='store_true',required=True);p.parse_args()
root=Path(__file__).resolve().parents[1];dest=root/'local/fixtures';dest.mkdir(parents=True,exist_ok=True)
url='https://customer-zfvk87n0pz2x23y7.cloudflarestream.com/b974c73d02ed8545545fa611e71d8cc5/downloads/default.mp4?filename=USG-17-MI_WR.mp4'
video=dest/'recorded-video.mkv';delayed=dest/'recorded-delayed.mkv'
if not video.exists():subprocess.run(['ffmpeg','-nostdin','-v','error','-y','-ss','180','-i',url,'-t','12','-vf','scale=320:-2','-c:v','mpeg4','-q:v','8','-ac','1','-ar','16000','-c:a','pcm_s16le',str(video)],check=True,timeout=90)
subprocess.run(['ffmpeg','-nostdin','-v','error','-y','-i',str(video),'-itsoffset','2','-i',str(video),'-map','0:v','-map','1:a','-c','copy',str(delayed)],check=True)
manifest={'source_url':url,'license':'public domain','source_record':'https://www.jfklibrary.org/learn/about-jfk/historic-speeches/inaugural-address','source_interval_seconds':[180,192],'transform':'320px MPEG4/PCM16; original recorded camera frames and speech; audio delayed 2 seconds in derived MKV','files':[{ 'filename':f.name,'sha256':hashlib.sha256(f.read_bytes()).hexdigest()} for f in [video,delayed]]}
(root/'docs/evidence/recorded-video-source.json').write_text(json.dumps(manifest,indent=2)+'\n')
