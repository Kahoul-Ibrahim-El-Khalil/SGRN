"""Async HTTP clients. Every call takes the caller's token: no shared privileged identity."""
from __future__ import annotations

import json
import asyncio
import time
import uuid
from copy import deepcopy
from typing import Any
from urllib.parse import quote

import httpx


def _auth(t_token: str, t_request_id: str | None = None) -> dict[str, str]:
    headers = {"Authorization": f"Bearer {t_token}", "Accept": "application/json"}
    if t_request_id:
        headers["X-Request-ID"] = t_request_id
    return headers


async def _backoff(t_response: httpx.Response | None, t_attempt: int) -> None:
    retry_after = t_response.headers.get("Retry-After") if t_response is not None else None
    try:
        delay = min(5.0, max(0.0, float(retry_after))) if retry_after else 0.15 * (2 ** t_attempt)
    except ValueError:
        delay = 0.15 * (2 ** t_attempt)
    await asyncio.sleep(delay)


class DatastoreClient:
    def __init__(self, base_url: str, http: httpx.AsyncClient):
        self._base = base_url.rstrip("/")
        self._http = http

    async def _request(self, t_method: str, t_path: str, t_token: str, *, retry: bool = True, **kwargs: Any) -> httpx.Response:
        attempts = 3 if retry else 1
        request_id = uuid.uuid4().hex
        custom_headers = kwargs.pop("headers", {})
        for attempt in range(attempts):
            response: httpx.Response | None = None
            try:
                headers = {**_auth(t_token, request_id), **custom_headers}
                response = await self._http.request(t_method, f"{self._base}{t_path}", headers=headers, **kwargs)
                if response.status_code not in {429, 502, 503, 504} or attempt == attempts - 1:
                    response.raise_for_status()
                    return response
            except (httpx.ConnectError, httpx.ConnectTimeout, httpx.ReadTimeout, httpx.NetworkError):
                if attempt == attempts - 1:
                    raise
            await _backoff(response, attempt)
        raise RuntimeError("unreachable retry state")

    async def search(self, token: str, query: str, *, mode: str = "fts", limit: int = 10,
                     offset: int = 0, organisation: str | None = None,
                     domain: str | None = None, path_prefix: str | None = None,
                     embedding: list[float] | None = None) -> dict:
        body: dict[str, Any] = {"query": query, "mode": mode, "limit": limit, "offset": offset}
        if organisation:
            body["organisation"] = organisation
        if domain:
            body["domain"] = domain
        if path_prefix:
            body["path_prefix"] = path_prefix
        if embedding is not None:
            body["embedding"] = "[" + ",".join(format(float(value), ".9g") for value in embedding) + "]"
        r = await self._request("POST", "/api/v1/search", token, json=body)
        return r.json()

    async def document(self, token: str, file_id: int, *, full: bool = False) -> dict:
        r = await self._request("GET", "/api/v1/search/document", token,
                                params={"file_id": file_id, "full": "1" if full else "0"})
        return r.json()

    async def chunk(self, token: str, chunk_id: int) -> dict:
        r = await self._request("GET", "/api/v1/search/chunk", token, params={"chunk_id": chunk_id})
        return r.json()

    async def chunks(self, token: str, chunk_ids: list[int]) -> dict[int, dict]:
        """Fetch permitted chunks in one request; fall back for older datastores."""
        ids = list(dict.fromkeys(int(value) for value in chunk_ids if int(value) > 0))
        if not ids:
            return {}
        try:
            response = await self._request("POST", "/api/v1/search/chunks", token, json={"chunk_ids": ids})
        except httpx.HTTPStatusError as exc:
            if exc.response.status_code not in {404, 405}:
                raise
            response_items = await asyncio.gather(*(self.chunk(token, chunk_id) for chunk_id in ids))
            return {int(item["chunk_id"]): item for item in response_items}
        return {int(item["chunk_id"]): item for item in response.json()}

    async def allowed_file_ids(self, token: str, file_ids: list[int]) -> set[int]:
        """Which of these files may this caller read?

        Preferred: a batch endpoint `POST /api/v1/search/access` {"file_ids": [...]}
        -> {"allowed": [...]} (NEW, to be added in the datastore, task D1).
        Fallback while it does not exist: probe each file; 200 means readable.
        """
        if not file_ids:
            return set()
        try:
            r = await self._request("POST", "/api/v1/search/access", token, retry=False, json={"file_ids": file_ids})
        except httpx.HTTPStatusError as exc:
            if exc.response.status_code not in {404, 405}:
                raise
            r = None
        if r is None:
            allowed: set[int] = set()
            semaphore = asyncio.Semaphore(8)

            async def probe(fid: int) -> tuple[int, bool]:
                async with semaphore:
                    try:
                        await self.document(token, fid)
                        return fid, True
                    except httpx.HTTPStatusError as exc:
                        if exc.response.status_code not in {401, 403, 404}:
                            raise
                        return fid, False

            results = await asyncio.gather(*(probe(fid) for fid in file_ids))
            return {fid for fid, permitted in results if permitted}
        if r.status_code == 200:
            return {int(x) for x in r.json().get("allowed", [])}
        return set()


class GatewayClient:
    def __init__(self, base_url: str, http: httpx.AsyncClient):
        self._base = base_url.rstrip("/")
        self._http = http
        self._cache: dict[tuple[str, str, str], tuple[float, Any]] = {}
        self._cache_ttl_s = 0.5

    def _cacheKey(self, t_token: str, t_path: str) -> tuple[str, str, str]:
        # Keep the bearer token out of the cache key while preventing cross-user
        # reads from sharing a cached live value.
        import hashlib
        return hashlib.sha256(t_token.encode()).hexdigest(), t_path, self._base

    async def _cachedGet(self, t_token: str, t_path: str) -> Any:
        key = self._cacheKey(t_token, t_path)
        now = time.monotonic()
        cached = self._cache.get(key)
        if cached and cached[0] > now:
            return deepcopy(cached[1])
        value = await self._get(t_token, t_path)
        self._cache[key] = (now + self._cache_ttl_s, value)
        if len(self._cache) > 512:
            self._cache = {k: v for k, v in self._cache.items() if v[0] > now}
        return deepcopy(value)

    async def _request(self, t_method: str, t_path: str, t_token: str, *, retry: bool = True, **kwargs: Any) -> httpx.Response:
        attempts = 3 if retry else 1
        request_id = uuid.uuid4().hex
        custom_headers = kwargs.pop("headers", {})
        for attempt in range(attempts):
            response: httpx.Response | None = None
            try:
                response = await self._http.request(t_method, f"{self._base}{t_path}",
                                                    headers={**_auth(t_token, request_id), **custom_headers}, **kwargs)
                if response.status_code not in {429, 502, 503, 504} or attempt == attempts - 1:
                    response.raise_for_status()
                    return response
            except (httpx.ConnectError, httpx.ConnectTimeout, httpx.ReadTimeout, httpx.NetworkError):
                if attempt == attempts - 1:
                    raise
            await _backoff(response, attempt)
        raise RuntimeError("unreachable retry state")

    async def _get(self, t_token: str, t_path: str) -> Any:
        r = await self._request("GET", t_path, t_token)
        return r.json()

    async def data(self, token: str, path: str = "") -> Any:
        return await self._cachedGet(token, f"/data/{path.lstrip('/')}")

    async def tags(self, token: str) -> Any:
        return await self._cachedGet(token, "/tags")

    async def tag(self, token: str, name: str) -> Any:
        return await self._cachedGet(token, f"/tags/{quote(name, safe='')}")

    async def alarms(self, token: str) -> Any:
        """Fetch active alarms if the gateway exposes /alarms; otherwise degrade cleanly."""
        try:
            return await self._cachedGet(token, "/alarms")
        except httpx.HTTPStatusError as exc:
            if exc.response.status_code in {404, 405, 501}:
                return {"available": False, "alarms": [], "note": "Gateway does not expose /alarms."}
            raise

    async def data_many(self, token: str, paths: list[str]) -> dict[str, Any]:
        """Read multiple twin paths concurrently over the shared connection pool."""
        clean = list(dict.fromkeys(path.strip().strip("/") for path in paths if path.strip()))
        if not clean:
            return {}
        semaphore = asyncio.Semaphore(8)

        async def read(path: str) -> Any:
            async with semaphore:
                return await self.data(token, path)

        results = await asyncio.gather(*(read(path) for path in clean))
        return dict(zip(clean, results))

    async def tags_many(self, token: str, names: list[str]) -> dict[str, Any]:
        clean = list(dict.fromkeys(name.strip() for name in names if name.strip()))
        if not clean:
            return {}
        semaphore = asyncio.Semaphore(8)

        async def read(name: str) -> Any:
            async with semaphore:
                return await self.tag(token, name)

        results = await asyncio.gather(*(read(name) for name in clean))
        return dict(zip(clean, results))

    async def write_tag(self, token: str, name: str, value: Any) -> Any:
        r = await self._request("POST", f"/tags/{quote(name, safe='')}", token, retry=False,
                                content=json.dumps(value), headers={"Content-Type": "application/json"})
        prefix = self._cacheKey(token, f"/tags/{quote(name, safe='')}")
        self._cache.pop(prefix, None)
        return r.json()
