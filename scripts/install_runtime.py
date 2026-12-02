#!/usr/bin/env python3
"""Finish an explicit cmake --install prefix. Never invokes systemctl or downloads models."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys

p = argparse.ArgumentParser(description=__doc__)
p.add_argument('--prefix', type=Path, required=True)
p.add_argument('--config-dir', type=Path, required=True)
p.add_argument('--unit-dir', type=Path, required=True)
p.add_argument('--data-dir', type=Path, required=True)
p.add_argument('--model', type=Path, required=True)
p.add_argument('--import-dir', type=Path, required=True)
p.add_argument('--python', default=sys.executable, help='Interpreter used to create the installed venv')
p.add_argument('--venv', type=Path, help='Use an existing venv instead of creating/installing one')
p.add_argument('--port', type=int, default=8788)
p.add_argument('--mcp-port', type=int, default=28789)
p.add_argument('--device', default='cpu'); p.add_argument('--precision', default='auto'); p.add_argument('--threads', type=int, default=4)
a = p.parse_args()
for key in ('prefix', 'config_dir', 'unit_dir', 'data_dir', 'model', 'import_dir'):
    value = getattr(a, key).absolute()
    if any(c in str(value) for c in '\n\r\x00'):
        p.error('Paths must not contain control characters')
    setattr(a, key, value)
config = a.config_dir / 'config.json'
envfile = a.config_dir / 'runtime.env'
units = [a.unit_dir / name for name in ('ssakd.service', 'ssak-mcp.service')]
for path in (config, envfile, *units):
    if path.exists(): p.error(f'Refusing to overwrite existing installation: {path}')
for path in (a.config_dir, a.unit_dir, a.data_dir): path.mkdir(parents=True, exist_ok=True)
os.umask(0o077)
venv = a.venv.absolute() if a.venv else a.prefix / 'share/ssak/venv'
if not a.venv:
    if venv.exists(): p.error('Existing venv: pass --venv explicitly')
    subprocess.run([a.python, '-m', 'venv', str(venv)], check=True)
    subprocess.run([str(venv / 'bin/python'), '-m', 'pip', 'install', '-r', str(a.prefix / 'share/ssak/adapters/requirements.txt'), '-r', str(a.prefix / 'share/ssak/mcp/requirements.txt')], check=True)
python = venv / 'bin/python'
# Do not resolve the interpreter symlink: that would escape the virtual environment.
subprocess.run([str(python), '-c', 'import faster_whisper, mcp, httpx, uvicorn'], check=True)
settings = {'data_dir': str(a.data_dir), 'import_dir': str(a.import_dir), 'model': str(a.model),
    'worker': str(a.prefix / 'share/ssak/adapters/asr_worker.py'), 'python': str(python),
    'helpers': str(a.prefix / 'bin'), 'port': a.port, 'mcp_port': a.mcp_port,
    'device': a.device, 'precision': a.precision, 'threads': a.threads}
config.write_text(json.dumps(settings, indent=2) + '\n')

def quote(value):
    return '"' + str(value).replace('\\', '\\\\').replace('"', '\\"').replace('%', '%%') + '"'

envfile.write_text('SSAK_DATA=' + quote(a.data_dir).replace('%%','%') + '\nSSAK_URL=http://127.0.0.1:' + str(a.port) + '\nSSAK_MCP_PORT=' + str(a.mcp_port) + '\n')
share = a.prefix / 'share/ssak'
for name, target in zip(('ssakd.service', 'ssak-mcp.service'), units):
    text = (share / 'deployments' / name).read_text()
    lines = []
    for line in text.splitlines():
        if line.startswith('ExecStart='):
            args = [a.prefix / 'bin/ssakd', '--config', config] if name == 'ssakd.service' else [python, share / 'mcp/bridge.py', '--http']
            line = 'ExecStart=' + ' '.join(quote(v).replace('$', '$$') for v in args)
        elif line.startswith('Environment='): continue
        lines.append(line)
        if line == '[Service]':
            unit_path = str(envfile).replace('\\', r'\x5c').replace(' ', r'\x20').replace('\t', r'\x09').replace('%', '%%')
            lines.append('EnvironmentFile=' + unit_path)
    target.write_text('\n'.join(lines) + '\n')
print(json.dumps({'config': str(config), 'python': str(python), 'units': [str(x) for x in units], 'services_activated': False}))
