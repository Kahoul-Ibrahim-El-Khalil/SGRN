#!/usr/bin/env python3
from __future__ import annotations
import argparse, shutil
from pathlib import Path
ROOT = Path(__file__).resolve().parents[1]
def main() -> int:
    p = argparse.ArgumentParser(); p.add_argument("--data-dir", type=Path, default=Path.home() / ".sgrn"); p.add_argument("--build-dir", type=Path, default=ROOT / "sgrn/web/platform/build"); a = p.parse_args()
    if not (a.build_dir / "index.html").is_file(): p.error(f"dashboard build is missing index.html: {a.build_dir}")
    target = a.data_dir / "platform/dashboard"; target.mkdir(parents=True, exist_ok=True); shutil.copytree(a.build_dir, target, dirs_exist_ok=True); print(f"Installed platform dashboard: {target}"); return 0
if __name__ == "__main__": raise SystemExit(main())
