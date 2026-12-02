#!/usr/bin/env python3
"""Inference only. Sister-Studio 59c1cf6, inference_worker.py:317-346,506-574.
Adapted local-only CPU engine and word output; no TTS, downloads or domain logic.
"""
import argparse
import contextlib
import hashlib
import importlib
import re
import json
import os
import sys
import time
from pathlib import Path
os.environ['HF_HUB_OFFLINE'] = '1'
os.environ['TRANSFORMERS_OFFLINE'] = '1'
os.environ['OMP_NUM_THREADS'] = '4'
# The service cgroup supplies the RSS cap. RLIMIT_CPU bounds an isolated inference.
import resource
resource.setrlimit(resource.RLIMIT_CPU, (1800, 1800))
# Stop inference if its owning daemon dies (Linux local-first profile).
if sys.platform == 'linux':
    import ctypes, signal
    parent = os.getppid()
    ctypes.CDLL(None).prctl(1, signal.SIGKILL)
    if os.getppid() != parent:
        sys.exit(1)

def infer(req):
    if req['schema'] != 'ssak.inference/1':
        raise ValueError('Protocol mismatch')
    model_path = Path(req['model']).resolve(strict=True)
    started = time.monotonic()
    language = req['language']
    if language == 'auto':
        language = None
    elif '-' in language:
        language = language.split('-')[0].lower()
    with contextlib.redirect_stdout(sys.stderr):
        if (model_path / 'model.bin').is_file():
            from faster_whisper import WhisperModel
            import importlib.metadata
            model = WhisperModel(str(model_path), device='cpu', compute_type='int8', cpu_threads=4, num_workers=1, local_files_only=True)
            cold = time.monotonic() - started
            segments, info = model.transcribe(req['audio_path'], language=language, task='transcribe', word_timestamps=True, beam_size=5, condition_on_previous_text=False)
            chunks, texts = [], []
            for s in segments:
                texts.append(s.text)
                for w in s.words or []:
                    if w.end > w.start:
                        chunks.append({'text': w.word, 'timestamp': [w.start, min(w.end, info.duration)]})
            duration, lang = info.duration, info.language
            engine = 'faster-whisper/' + importlib.metadata.version('faster-whisper')
        else:
            import torch
            import soundfile as sf
            from transformers import pipeline
            import importlib.metadata
            model = pipeline('automatic-speech-recognition', model=str(model_path), device='cpu', dtype=torch.float32, chunk_length_s=30)
            cold = time.monotonic() - started
            audio, rate = sf.read(req['audio_path'], dtype='float32')
            res = model({'raw': audio, 'sampling_rate': rate}, generate_kwargs={'task': 'transcribe', **({'language': language} if language else {})}, return_timestamps='word', batch_size=1)
            chunks, texts = res.get('chunks', []), [res['text']]
            duration, lang = len(audio)/rate, language or 'auto'
            engine = 'transformers/' + importlib.metadata.version('transformers')
    elapsed = time.monotonic() - started
    import resource
    fingerprints = {}
    for name in ('model.bin','config.json','tokenizer.json','model.safetensors'):
        path = model_path/name
        if path.is_file():
            with path.open('rb') as file:
                fingerprints[name] = hashlib.file_digest(file, 'sha256').hexdigest()
    return {'model_fingerprints': fingerprints, 'text': ''.join(texts).strip(), 'chunks': chunks, 'model': model_path.name,
            'revision': model_path.name if re.fullmatch('[0-9a-f]{40}', model_path.name) else None, 'engine': engine, 'language': lang,
            'timestamp_granularity': 'word', 'audio_seconds': duration,
            'transcription_seconds': round(elapsed, 3), 'cold_load_seconds': round(cold, 3),
            'realtime_factor': round(elapsed/max(.001, duration), 3),
            'peak_rss_kib': resource.getrusage(resource.RUSAGE_SELF).ru_maxrss}

if __name__ == '__main__':
    p = argparse.ArgumentParser()
    p.add_argument('--request')
    p.add_argument('--stdio', action='store_true')
    p.add_argument('--check-model')
    args = p.parse_args()
    try:
        if args.check_model is not None:
            model_path = Path(args.check_model)
            module = 'faster_whisper' if (model_path/'model.bin').is_file() else 'transformers'
            with contextlib.redirect_stdout(sys.stderr):
                importlib.import_module(module)
            print(json.dumps({'worker_available': True, 'engine': module, 'local_only': True}))
            sys.exit(0)
        raw = sys.stdin.read(65537) if args.stdio else Path(args.request).read_text()
        if len(raw) > 65536:
            raise ValueError('Request too large')
        req = json.loads(raw)
        print(json.dumps(infer(req), ensure_ascii=False, allow_nan=False))
    except Exception as exc:
        print('ASR unavailable: ' + type(exc).__name__, file=sys.stderr)
        sys.exit(1)
