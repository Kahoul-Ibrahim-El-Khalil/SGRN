"""python -m sgrn_prompt [serve | index-local PATH | index-datastore QUERY...]"""
from __future__ import annotations

import asyncio
import os
import sys

from .config import Settings


def main(argv: list[str] | None = None) -> int:
    if argv is None:
        argv = sys.argv[1:]
    s = Settings()
    cmd = argv[0] if argv else "serve"
    if cmd == "serve":
        import uvicorn
        from .api import create_app
        uvicorn.run(create_app(s), host=s.host, port=s.port)
        return 0
    from .knowledge import index_datastore, index_local_dir, load_vectorstore, make_embeddings, save_vectorstore
    vs = load_vectorstore(make_embeddings(s), s.vstore_path)
    if cmd == "index-local" and len(argv) == 2:
        print("docs, chunks:", index_local_dir(argv[1], vs))
    elif cmd == "index-datastore" and len(argv) >= 2:
        import httpx
        from .clients import DatastoreClient
        token = os.environ["SGRN_PROMPT_SERVICE_TOKEN"]  # service-account token able to read the domain
        if not s.datastore_url:
            raise SystemExit("set SGRN_PROMPT_DATASTORE_URL")

        async def run():
            async with httpx.AsyncClient(timeout=s.http_timeout_s, verify=s.verify_tls) as h:
                return await index_datastore(DatastoreClient(s.datastore_url, h), token, argv[1:], vs)
        print("docs, chunks:", asyncio.run(run()))
    else:
        print(__doc__)
        return 2
    save_vectorstore(vs, s.vstore_path)
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
