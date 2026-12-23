#!/usr/bin/env python3
"""Install the SGRN control-plane API, dashboard, and systemd unit."""
from __future__ import annotations
import argparse, shutil, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PLATFORM = ROOT / "sgrn" / "python" / "platform"

def main() -> int:
    p = argparse.ArgumentParser()
    p.add_argument("--data-dir", type=Path, default=Path.home() / ".sgrn")
    p.add_argument("--python", default=sys.executable)
    p.add_argument("--no-install", action="store_true")
    a = p.parse_args()
    venv = a.data_dir / "venv" / "platform"
    (a.data_dir / "platform").mkdir(parents=True, exist_ok=True)
    venv.parent.mkdir(parents=True, exist_ok=True)
    if not (venv / "bin" / "python").exists(): subprocess.run([a.python, "-m", "venv", str(venv)], cwd=ROOT, check=True)
    if not a.no_install: subprocess.run([str(venv / "bin" / "pip"), "install", "-e", str(PLATFORM)], cwd=ROOT, check=True)
    print(f"Platform runtime: {venv}")
    return 0

if __name__ == "__main__": raise SystemExit(main())
