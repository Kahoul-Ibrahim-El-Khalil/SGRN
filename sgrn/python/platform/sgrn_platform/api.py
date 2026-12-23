from __future__ import annotations

from contextlib import asynccontextmanager

import httpx
from fastapi import Depends, FastAPI, Header, HTTPException, Request

from .config import Settings


def _token(authorization: str | None, cookie: str | None) -> str:
    if authorization and authorization.lower().startswith("bearer "):
        return authorization[7:].strip()
    for part in (cookie or "").split(";"):
        if part.strip().startswith("SGRN_SESSION="):
            return part.strip().split("=", 1)[1]
    raise HTTPException(401, "missing bearer token")


def create_app(settings: Settings | None = None) -> FastAPI:
    settings = settings or Settings()

    @asynccontextmanager
    async def lifespan(app: FastAPI):
        app.state.http = httpx.AsyncClient(timeout=settings.timeout_s)
        yield
        await app.state.http.aclose()

    app = FastAPI(title="SGRN prompt control worker", version="0.1.0", lifespan=lifespan)

    async def authenticated(
        request: Request,
        authorization: str | None = Header(default=None),
        cookie: str | None = Header(default=None),
    ) -> str:
        token = _token(authorization, cookie)
        try:
            response = await request.app.state.http.get(
                f"{settings.datastore_url.rstrip('/')}/api/v1/auth/introspect",
                headers={"Authorization": f"Bearer {token}"},
            )
        except httpx.HTTPError as exc:
            raise HTTPException(503, "datastore identity service unavailable") from exc
        if response.status_code in (401, 403):
            raise HTTPException(401, "invalid or expired token")
        if response.status_code != 200:
            raise HTTPException(503, "datastore identity service unavailable")
        return token

    async def platform_admin(
        request: Request,
        authorization: str | None = Header(default=None),
        cookie: str | None = Header(default=None),
    ) -> str:
        token = await authenticated(request, authorization, cookie)
        try:
            response = await request.app.state.http.get(
                f"{settings.datastore_url.rstrip('/')}/api/v1/auth/introspect",
                headers={"Authorization": f"Bearer {token}"},
            )
        except httpx.HTTPError as exc:
            raise HTTPException(503, "datastore identity service unavailable") from exc
        claims = response.json().get("user", response.json())
        if not claims.get("is_platform_admin", False) and int(claims.get("admin_level", 0) or 0) < 3:
            raise HTTPException(403, "platform administrator permission required")
        return token

    @app.get("/api/v1/config")
    async def get_config(token: str = Depends(authenticated)) -> dict:
        response = await app.state.http.get(
            f"{settings.prompt_url.rstrip('/')}/v1/config",
            headers={"Authorization": f"Bearer {token}"},
        )
        if response.status_code >= 400:
            raise HTTPException(502, "prompt configuration is unavailable")
        return {
            "platform": {
                "datastore_url": settings.datastore_url,
                "gateway_url": settings.gateway_url,
                "prompt_url": settings.prompt_url,
                "ollama_url": settings.ollama_url,
            },
            "prompt": response.json(),
        }

    @app.put("/api/v1/config")
    async def update_config(payload: dict, token: str = Depends(platform_admin)) -> dict:
        response = await app.state.http.put(
            f"{settings.prompt_url.rstrip('/')}/v1/config",
            json=payload,
            headers={"Authorization": f"Bearer {token}"},
        )
        if response.status_code >= 400:
            raise HTTPException(response.status_code, response.text[:500] or "configuration update failed")
        return response.json()

    @app.post("/api/v1/llm/load")
    async def load_llm(token: str = Depends(platform_admin)) -> dict:
        response = await app.state.http.post(
            f"{settings.prompt_url.rstrip('/')}/v1/llm/load",
            headers={"Authorization": f"Bearer {token}"},
        )
        if response.status_code >= 400:
            raise HTTPException(response.status_code, response.text[:500] or "LLM load failed")
        return response.json()

    return app
