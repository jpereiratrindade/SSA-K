#!/usr/bin/env python3
import hashlib,json,sys
from pathlib import Path
root=Path(__file__).resolve().parents[1]
studio=Path(sys.argv[1])
report=[]
for p in (root/'vendor/sister').rglob('*'):
 if not p.is_file():continue
 rel=p.relative_to(root/'vendor/sister')
 source=studio/'apps/audio'/rel
 report.append({'source':'apps/audio/'+str(rel),'sha256':hashlib.sha256(p.read_bytes()).hexdigest(),'identical':p.read_bytes()==source.read_bytes()})
p=root/'tests/regression/VoiceSpeakersTests.cpp'
report.append({'source':'apps/audio/tests/'+p.name,'sha256':hashlib.sha256(p.read_bytes()).hexdigest(),'identical':p.read_bytes()==(studio/'apps/audio/tests'/p.name).read_bytes()})
print(json.dumps(report,indent=2))
assert all(r['identical'] for r in report)
