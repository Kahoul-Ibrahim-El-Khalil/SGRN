#!/usr/bin/env python3
"""Compatibility installer for a built prompt dashboard.

The normal path is ``xmake build sgrn`` followed by ``sgrn install``; the
supervisor embeds the Vite output and extracts it into this same target.
"""

from __future__ import annotations

import argparse
import shutil
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--data-dir", type=Path, default=Path.home() / ".sgrn")
    parser.add_argument("--build-dir", type=Path, default=ROOT / "sgrn" / "web" / "prompt" / "build")
    args = parser.parse_args()

    source = args.build_dir.resolve()
    if not (source / "index.html").is_file():
        parser.error(f"dashboard build is missing index.html: {source}")
    target = args.data_dir / "prompt" / "dashboard"
    target.mkdir(parents=True, exist_ok=True)
    shutil.copytree(source, target, dirs_exist_ok=True)
    print(f"Installed prompt dashboard: {target}")
    print("Nginx URL: /sgrn/prompt/ (authenticated unified platform namespace)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
