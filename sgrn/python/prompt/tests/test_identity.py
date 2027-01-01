import httpx
import pytest
from fastapi import HTTPException

from sgrn_prompt.config import Settings
from sgrn_prompt.identity import IdentityResolver


def _resolver(t_upstream, **kw):
    s = Settings(identity_provider="datastore", datastore_url="http://ds", **kw)
    return IdentityResolver(s, httpx.AsyncClient(transport=httpx.MockTransport(t_upstream)))


async def test_introspect_ok_and_cached(upstream):
    upstream.handlers.append(lambda r: httpx.Response(200, json={
        "id": 7, "email": "a@b", "organisation": "o", "domain": "d", "admin_level": 2,
        "is_platform_admin": False, "actor_type": "user"}) if r.url.path == "/api/v1/auth/introspect" else None)
    r = _resolver(upstream)
    a = await r.resolve("t1")
    b = await r.resolve("t1")
    assert a.admin_level == 2 and a.user_id == "7" and a.token == "t1"
    assert len(upstream.calls) == 1  # second call served from cache
    assert upstream.calls[0].headers["authorization"] == "Bearer t1"


async def test_falls_back_to_user_info_when_introspect_missing(upstream):
    upstream.handlers.append(lambda r: httpx.Response(200, json={
        "id": 3, "email": "u@x", "organisation": "o", "domain": "d"}) if r.url.path == "/api/v1/query/user/info" else None)
    ident = await _resolver(upstream).resolve("t2")
    assert ident.user_id == "3" and ident.admin_level == 0


async def test_rejects_bad_token(upstream):
    upstream.handlers.append(lambda r: httpx.Response(401, json={}))
    with pytest.raises(HTTPException) as e:
        await _resolver(upstream).resolve("bad")
    assert e.value.status_code == 401


async def test_unreachable_is_503():
    def boom(request):
        raise httpx.ConnectError("down")
    r = IdentityResolver(Settings(identity_provider="datastore", datastore_url="http://ds"),
                         httpx.AsyncClient(transport=httpx.MockTransport(boom)))
    with pytest.raises(HTTPException) as e:
        await r.resolve("x")
    assert e.value.status_code == 503


async def test_evict(upstream):
    upstream.handlers.append(lambda r: httpx.Response(200, json={"id": 1, "email": "e"}))
    r = _resolver(upstream)
    await r.resolve("t")
    r.evict("t")
    await r.resolve("t")
    assert len(upstream.calls) == 2
