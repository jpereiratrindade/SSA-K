#!/usr/bin/env python3
import json,sys
from pathlib import Path
report=json.loads((Path(__file__).resolve().parents[1]/'docs/acceptance.json').read_text())
failed=[k for k,v in report['criteria'].items() if v['status']!='pass']
if failed:print('Stable release blocked: '+', '.join(failed),file=sys.stderr);sys.exit(1)
print('A01–A15 pass')
