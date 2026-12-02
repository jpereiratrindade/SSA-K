#!/usr/bin/env python3
"""Run the real RRS-K/RRS-W handoff and recovery in disposable stores.
Uses the consolidated real-media harness; existing services are never modified.
"""
import argparse
from pathlib import Path
import subprocess
import sys
root=Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser(description=__doc__)
p.add_argument('--rrsk',type=Path,required=True);p.add_argument('--rrsw',type=Path,required=True)
p.add_argument('--config',type=Path,default=root/'local/ssak.json')
p.add_argument('--out',type=Path,default=root/'docs/evidence/consolidation/rrsw-demo.json')
a=p.parse_args()
subprocess.run([sys.executable,str(root/'scripts/consolidation_smoke.py'),'--config',str(a.config),'--rrsk',str(a.rrsk),'--rrsw',str(a.rrsw),'--out',str(a.out)],check=True)
