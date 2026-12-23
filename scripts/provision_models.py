#!/usr/bin/env python3
"""Provision runtime document, embedding, and chat models for SGRN."""
from __future__ import annotations

import argparse
import os
import shutil
import subprocess
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]


def copy_docling_models(data_dir: Path, source: Path | None) -> Path | None:
    target = data_dir / "docling" / "models"
    marker = target / "layout_heron.onnx"
    if marker.is_file():
        return target

    candidates = [
        source,
        Path(os.environ["DOCLING_RS_MODELS_DIR"]) if os.environ.get("DOCLING_RS_MODELS_DIR") else None,
        ROOT / "third_party" / "docling" / ".models",
        Path.home() / ".local" / "share" / "sgrn" / "docling" / "models",
    ]
    for candidate in candidates:
        if candidate and (candidate / "layout_heron.onnx").is_file() and candidate.resolve() != target.resolve():
            target.mkdir(parents=True, exist_ok=True)
            for item in candidate.iterdir():
                destination = target / item.name
                if item.is_dir():
                    shutil.copytree(item, destination, dirs_exist_ok=True)
                else:
                    shutil.copy2(item, destination)
            return target
    return None


def pull_ollama_models(models: list[str], skip: bool) -> None:
    if skip:
        print("[models] Ollama provisioning skipped")
        return
    ollama = shutil.which("ollama")
    if not ollama:
        print("[models] WARNING: ollama is not installed; install it and rerun this step")
        return
    for model in models:
        print(f"[models] pulling Ollama model {model}")
        subprocess.run([ollama, "pull", model], check=True)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--data-dir", type=Path, default=Path.home() / ".local" / "share" / "sgrn")
    parser.add_argument("--docling-source", type=Path)
    parser.add_argument("--llm-model", default=os.getenv("SGRN_PROMPT_LLM_MODEL", "qwen3:8b"))
    parser.add_argument("--embedding-model", default=os.getenv("SGRN_PROMPT_EMBED_MODEL", "bge-m3"))
    parser.add_argument("--skip-ollama", action="store_true")
    args = parser.parse_args()

    args.data_dir.mkdir(parents=True, exist_ok=True)
    docling = copy_docling_models(args.data_dir, args.docling_source)
    if docling:
        print(f"[models] Docling models: {docling}")
    else:
        print("[models] WARNING: Docling models were not found; PDF/OCR indexing may fail")
    pull_ollama_models([args.llm_model, args.embedding_model], args.skip_ollama)
    print(f"[models] LLM={args.llm_model} embeddings={args.embedding_model}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
