#!/usr/bin/env python3
"""Install the independently deployable SGRN prompt service.

This intentionally does not install or configure the gateway/datastore. The
prompt service consumes their public APIs when URLs are supplied in
``prompt.env``.
"""

from __future__ import annotations

import argparse
import subprocess
import sys
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
PROMPT = ROOT / "sgrn" / "python" / "prompt"


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--data-dir", type=Path, default=Path.home() / ".sgrn")
    parser.add_argument("--python", default=sys.executable, help="Python interpreter used to create the venv")
    parser.add_argument("--no-install", action="store_true", help="Create the venv but skip pip installation")
    args = parser.parse_args()

    venv_dir = args.data_dir / "venv" / "prompt"
    prompt_data = args.data_dir / "prompt"
    prompt_data.mkdir(parents=True, exist_ok=True)
    venv_dir.parent.mkdir(parents=True, exist_ok=True)

    if not (venv_dir / "bin" / "python").exists():
        subprocess.run([args.python, "-m", "venv", str(venv_dir)], cwd=ROOT, check=True)

    if not args.no_install:
        pip = venv_dir / "bin" / "pip"
        subprocess.run([str(pip), "install", "-e", f"{PROMPT}[dev]"], cwd=ROOT, check=True)

    env_file = args.data_dir / "prompt.env"
    if not env_file.exists():
        env_file.write_text(
            "# Optional peers; leave either URL empty for standalone operation.\n"
            "SGRN_PROMPT_DATASTORE_URL=http://127.0.0.1:5000\n"
            "SGRN_PROMPT_GATEWAY_URL=http://127.0.0.1:8000\n"
            "SGRN_PROMPT_IDENTITY_PROVIDER=datastore\n"
            "SGRN_PROMPT_LLM_MODEL=qwen3:8b\n"
            "SGRN_PROMPT_EMBED_MODEL=bge-m3\n"
            "# Keep plant execution disabled until approval testing is complete.\n"
            "SGRN_PROMPT_EXECUTION_ENABLED=false\n"
            "SGRN_PROMPT_VSTORE_PATH=" + str(prompt_data / "sgrn_vectors.json") + "\n"
            "SGRN_PROMPT_PROPOSALS_DB=" + str(prompt_data / "sgrn_proposals.sqlite3") + "\n"
        )

    print(f"Created prompt service environment: {venv_dir}")
    print(f"Configuration: {env_file}")
    if args.no_install:
        print("Dependencies were not installed (--no-install).")
    else:
        print(f"Run directly: {venv_dir / 'bin' / 'sgrn-prompt'} serve")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
