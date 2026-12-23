"""Identity resolution: Bearer token -> Identity, validated by the datastore."""
from __future__ import annotations

import hashlib
import json
import time
from dataclasses import dataclass

import httpx
from fastapi import Header, HTTPException, Request

from .config import Settings


@dataclass(frozen=True)
class Identity:
    user_id: str
    email: str
    organisation: str
    domain: str
    admin_level: int
    is_platform_admin: bool
    actor_type: str  # "user" | "service"
    token: str  # forwarded to gateway/datastore; never logged

    @property
    def label(self) -> str:
        return f"{self.actor_type}:{self.email or self.user_id}"


def _key(token: str) -> str:
    return hashlib.sha256(token.encode()).hexdigest()


class IdentityResolver:
    """Resolves tokens with a small TTL cache. Safe to share across requests."""

    def __init__(self, settings: Settings, http: httpx.AsyncClient):
        self._s = settings
        self._http = http
        self._cache: dict[str, tuple[float, Identity]] = {}
        self._static: dict[str, dict] = json.loads(settings.static_tokens_json or "{}")

    def evict(self, token: str) -> None:
        self._cache.pop(_key(token), None)

    async def resolve(self, token: str) -> Identity:
        now = time.monotonic()
        hit = self._cache.get(_key(token))
        if hit and hit[0] > now:
            return hit[1]
        ident = await self._lookup(token)
        self._cache[_key(token)] = (now + self._s.introspect_ttl_s, ident)
        if len(self._cache) > 2048:  # crude bound
            self._cache = {k: v for k, v in self._cache.items() if v[0] > now}
        return ident

    async def _lookup(self, token: str) -> Identity:
        if self._s.identity_provider == "static":
            claims = self._static.get(token)
            if not claims:
                raise HTTPException(401, "invalid token")
            return self._from_claims(claims, token)
        if not self._s.datastore_url:
            raise HTTPException(503, "identity provider not configured")
        headers = {"Authorization": f"Bearer {token}", "Accept": "application/json"}
        base = self._s.datastore_url.rstrip("/")
        try:
            r = await self._http.get(f"{base}/api/v1/auth/introspect", headers=headers)
            if r.status_code == 404:  # endpoint not added yet: degrade to user/info
                r = await self._http.get(f"{base}/api/v1/query/user/info", headers=headers)
        except httpx.HTTPError as exc:
            raise HTTPException(503, f"identity provider unreachable: {exc}") from exc
        if r.status_code in (401, 403):
            raise HTTPException(401, "invalid or expired token")
        if r.status_code != 200:
            raise HTTPException(502, f"identity provider error {r.status_code}")
        return self._from_claims(r.json(), token)

    @staticmethod
    def _from_claims(c: dict, token: str) -> Identity:
        c = c.get("user", c)  # accept {"user": {...}} or flat claims
        return Identity(
            user_id=str(c.get("id", c.get("user_id", ""))),
            email=str(c.get("email", "")),
            organisation=str(c.get("organisation", "")),
            domain=str(c.get("domain") or ""),
            admin_level=int(c.get("admin_level", 0) or 0),
            is_platform_admin=bool(c.get("is_platform_admin", False)),
            actor_type=str(c.get("actor_type", "user")),
            token=token,
        )


def bearer_token(authorization: str | None = Header(default=None)) -> str:
    if not authorization or not authorization.lower().startswith("bearer "):
        raise HTTPException(401, "missing bearer token")
    return authorization[7:].strip()


async def current_identity(request: Request, authorization: str | None = Header(default=None)) -> Identity:
    token = bearer_token(authorization)
    return await request.app.state.identity.resolve(token)
