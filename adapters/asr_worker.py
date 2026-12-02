#!/usr/bin/env python3
"""Inference only. Sister-Studio 59c1cf6, inference_worker.py:317-346,506-574.
Adapted local-only CPU/ROCm engine and word output; no TTS, downloads or domain logic.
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
os.environ.setdefault('OMP_NUM_THREADS', '4')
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

# One-entry residency is used only by the explicit benchmark. Production process
# isolation releases all device memory after each job, as in the initial kernel.
_cached = None

def infer(req, retain_model=False):
    global _cached
    if req['schema'] != 'ssak.inference/1':
        raise ValueError('Protocol mismatch')
    model_path = Path(req['model']).resolve(strict=True)
    device, precision = req.get('device', 'cpu'), req.get('precision', 'auto')
    if precision == 'auto':
        precision = 'int8' if (model_path / 'model.bin').is_file() else ('float32' if device == 'cpu' else 'float16')
    threads = req.get('threads', 4)
    if not re.fullmatch(r'cpu|cuda(?::[0-9]{1,2})?', device) or not isinstance(threads, int) or not 1 <= threads <= 256:
        raise ValueError('Invalid hardware configuration')
    if precision not in ('int8', 'float16', 'float32', 'bfloat16'):
        raise ValueError('Invalid precision')
    os.environ['OMP_NUM_THREADS'] = str(threads)
    started = time.monotonic()
    key = (str(model_path), device, precision, threads)
    reused = _cached is not None and _cached[0] == key
    runtime = 'cpu'
    device_name = 'CPU'
    language = req['language']
    if language == 'auto':
        language = None
    elif '-' in language:
        language = language.split('-')[0].lower()
    with contextlib.redirect_stdout(sys.stderr):
        if (model_path / 'model.bin').is_file():
            from faster_whisper import WhisperModel
            import importlib.metadata
            if precision == 'bfloat16':
                raise ValueError('CTranslate2 does not support bfloat16 in this adapter')
            if device != 'cpu':
                # CTranslate2 CUDA is not a ROCm backend. ROCm uses Transformers.
                raise ValueError('Use Transformers model weights for the ROCm profile')
            model = _cached[1] if reused else WhisperModel(str(model_path), device=device, compute_type=precision, cpu_threads=threads, num_workers=1, local_files_only=True)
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
            torch.set_num_threads(threads)
            if precision == 'int8':
                raise ValueError('Transformers requires float32, float16 or bfloat16')
            if device != 'cpu':
                if not torch.cuda.is_available():
                    raise ValueError('Requested GPU unavailable; refusing silent CPU fallback')
                index = int(device.split(':')[1]) if ':' in device else 0
                if index >= torch.cuda.device_count():
                    raise ValueError('GPU index unavailable')
                runtime = 'rocm' if torch.version.hip else 'cuda'
                device_name = torch.cuda.get_device_name(index)
                if precision == 'bfloat16' and not torch.cuda.is_bf16_supported():
                    raise ValueError('Requested bfloat16 unsupported')
                torch.cuda.reset_peak_memory_stats(index)
            dtype = getattr(torch, precision)
            model = _cached[1] if reused else pipeline('automatic-speech-recognition', model=str(model_path), device=device, dtype=dtype, chunk_length_s=30)
            cold = time.monotonic() - started
            audio, rate = sf.read(req['audio_path'], dtype='float32')
            res = model({'raw': audio, 'sampling_rate': rate}, generate_kwargs={'task': 'transcribe', **({'language': language} if language else {})}, return_timestamps='word', batch_size=1)
            chunks, texts = res.get('chunks', []), [res['text']]
            duration, lang = len(audio)/rate, language or 'auto'
            engine = 'transformers/' + importlib.metadata.version('transformers')
    if retain_model:
        _cached = (key, model)
    else:
        _cached = None
    elapsed = time.monotonic() - started
    import resource
    fingerprints = {}
    for name in ('model.bin','config.json','tokenizer.json','model.safetensors'):
        path = model_path/name
        if path.is_file():
            with path.open('rb') as file:
                fingerprints[name] = hashlib.file_digest(file, 'sha256').hexdigest()
    return {'device': device, 'device_name': device_name, 'runtime': runtime,
            'precision': precision, 'threads': threads, 'model_resident_reused': reused,
            'model_fingerprints': fingerprints, 'text': ''.join(texts).strip(), 'chunks': chunks, 'model': model_path.name,
            'revision': model_path.name if re.fullmatch('[0-9a-f]{40}', model_path.name) else None, 'engine': engine, 'language': lang,
            'timestamp_granularity': 'word', 'audio_seconds': duration,
            'transcription_seconds': round(elapsed, 3), 'cold_load_seconds': round(cold, 3),
            'realtime_factor': round(elapsed/max(.001, duration), 3),
            'peak_rss_kib': resource.getrusage(resource.RUSAGE_SELF).ru_maxrss,
            'peak_device_allocated_bytes': int(torch.cuda.max_memory_allocated(index)) if runtime in ('rocm', 'cuda') else 0}

if __name__ == '__main__':
    p = argparse.ArgumentParser()
    p.add_argument('--request')
    p.add_argument('--stdio', action='store_true')
    p.add_argument('--check-model')
    p.add_argument('--benchmark-repeats', type=int, default=1)
    p.add_argument('--device', default='cpu')
    p.add_argument('--precision', default='auto')
    p.add_argument('--threads', type=int, default=4)
    args = p.parse_args()
    try:
        if args.check_model is not None:
            model_path = Path(args.check_model)
            module = 'faster_whisper' if (model_path/'model.bin').is_file() else 'transformers'
            with contextlib.redirect_stdout(sys.stderr):
                importlib.import_module(module)
                if not re.fullmatch(r'cpu|cuda(?::[0-9]{1,2})?', args.device) or not 1 <= args.threads <= 256:
                    raise ValueError('Invalid hardware configuration')
                if args.precision not in ('auto', 'int8', 'float32', 'float16', 'bfloat16'):
                    raise ValueError('Invalid precision')
                if module == 'faster_whisper':
                    import ctranslate2
                    if args.device != 'cpu' or (args.precision != 'auto' and args.precision not in ctranslate2.get_supported_compute_types('cpu')):
                        raise ValueError('Unsupported CTranslate2 hardware profile')
                else:
                    import torch
                    if args.precision == 'int8':
                        raise ValueError('Unsupported Transformers precision')
                    if args.device != 'cpu':
                        index = int(args.device.split(':')[1]) if ':' in args.device else 0
                        if not torch.cuda.is_available() or index >= torch.cuda.device_count():
                            raise ValueError('Requested GPU unavailable')
                        if args.precision == 'bfloat16' and not torch.cuda.is_bf16_supported():
                            raise ValueError('Requested bfloat16 unavailable')
            print(json.dumps({'worker_available': True, 'engine': module, 'local_only': True}))
            sys.exit(0)
        raw = sys.stdin.read(65537) if args.stdio else Path(args.request).read_text()
        if len(raw) > 65536:
            raise ValueError('Request too large')
        req = json.loads(raw)
        if not 1 <= args.benchmark_repeats <= 5:
            raise ValueError('Benchmark repeats must be between 1 and 5')
        if args.benchmark_repeats == 1:
            result = infer(req)
        else:
            result = {'schema': 'ssak.inference-benchmark/1', 'runs': [infer(req, retain_model=True) for _ in range(args.benchmark_repeats)]}
        print(json.dumps(result, ensure_ascii=False, allow_nan=False))
    except Exception as exc:
        print('ASR unavailable: ' + type(exc).__name__, file=sys.stderr)
        sys.exit(1)
