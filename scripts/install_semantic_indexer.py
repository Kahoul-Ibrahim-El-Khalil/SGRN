#!/usr/bin/env python3
"""Install the optional Garage + pgvector semantic indexing worker."""
from __future__ import annotations
import argparse, subprocess, sys
import os
from pathlib import Path
from urllib.parse import quote

ROOT = Path(__file__).resolve().parents[1]
PACKAGE = ROOT / "sgrn" / "python" / "semantic"

def main() -> int:
    p = argparse.ArgumentParser(description=__doc__)
    # Keep the installer default aligned with the systemd templates and native
    # supervisor. A different default creates a worker the deployed unit cannot see.
    p.add_argument("--data-dir", type=Path, default=Path.home() / ".sgrn")
    p.add_argument("--python", default=sys.executable)
    a = p.parse_args()
    venv = a.data_dir / "venv" / "semantic"
    venv.parent.mkdir(parents=True, exist_ok=True)
    if not (venv / "bin" / "python").exists():
        subprocess.run([a.python, "-m", "venv", str(venv)], cwd=ROOT, check=True)
    subprocess.run([str(venv / "bin" / "pip"), "install", "-e", str(PACKAGE)], cwd=ROOT, check=True)
    env_file = a.data_dir / "semantic.env"
    if not env_file.exists():
        # Reuse deployment credentials staged in .env when available. An
        # empty password creates a worker that starts but cannot reach Postgres.
        deployment_env: dict[str, str] = {}
        deployment_file = a.data_dir / ".env"
        if deployment_file.is_file():
            for raw in deployment_file.read_text().splitlines():
                key, separator, value = raw.partition("=")
                if separator and key in {"POSTGRES_PASSWORD", "GARAGE_ACCESS_KEY", "GARAGE_SECRET_KEY"}:
                    deployment_env[key] = value.strip().strip('"').strip("'")
        password = deployment_env.get("POSTGRES_PASSWORD", "")
        database_url = "postgresql://sgrn_datastore"
        if password:
            database_url += ":" + quote(password, safe="")
        database_url += "@127.0.0.1/sgrn"
        env_file.write_text(
            "# Generated from .env when available; keep this file mode 0600.\n"
            f"GARAGE_ACCESS_KEY={deployment_env.get('GARAGE_ACCESS_KEY', '')}\n"
            f"GARAGE_SECRET_KEY={deployment_env.get('GARAGE_SECRET_KEY', '')}\n"
            "SGRN_SEMANTIC_EMBED_MODEL=bge-m3\n"
            f"SGRN_SEMANTIC_DATABASE_URL={database_url}\n"
            "SGRN_SEMANTIC_S3_ENDPOINT=http://127.0.0.1:3900\n"
            "SGRN_SEMANTIC_S3_BUCKET=sgrn-uploads\n"
        )
        os.chmod(env_file, 0o600)
    print(f"Semantic indexer installed: {venv / 'bin' / 'sgrn-semantic-index'}")
    print(f"Semantic indexer configuration: {env_file}")
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
