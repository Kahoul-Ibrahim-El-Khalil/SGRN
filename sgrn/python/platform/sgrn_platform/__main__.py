from __future__ import annotations

import sys
import uvicorn

from .api import create_app
from .config import Settings


def main(argv: list[str] | None = None) -> int:
    args = sys.argv[1:] if argv is None else argv
    if not args or args[0] == "serve":
        settings = Settings()
        uvicorn.run(create_app(settings), host=settings.host, port=settings.port)
        return 0
    print("usage: sgrn-platform serve")
    return 2


if __name__ == "__main__":
    raise SystemExit(main())
