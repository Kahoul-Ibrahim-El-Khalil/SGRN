import json

import httpx

from sgrn_prompt.api import create_app
from sgrn_prompt.proposals import ProposalStore
from .conftest import auth


async def test_health_open(client):
    r = await client.get("/v1/health")
    assert r.status_code == 200 and r.json()["gateway"]["configured"] is True


async def test_requires_token(client):
    assert (await client.get("/v1/proposals")).status_code == 401
    assert (await client.get("/v1/proposals", headers={"Authorization": "Bearer nope"})).status_code == 401


def _seed(t_client, by="user:alice@x", t_tag="Valve"):
    return t_client.app.state.proposals.create(tag=t_tag, value=1, reason="r", observed=0, created_by=by)


async def test_visibility(client):
    _seed(client)
    mine = (await client.get("/v1/proposals", headers=auth("tok-alice"))).json()["proposals"]
    assert len(mine) == 1
    client.app.state.proposals.create(tag="X", value=1, reason="r", observed=0, created_by="user:other")
    assert len((await client.get("/v1/proposals", headers=auth("tok-alice"))).json()["proposals"]) == 1
    assert len((await client.get("/v1/proposals", headers=auth("tok-bob"))).json()["proposals"]) == 2  # admin_level 2


async def test_approve_executes_with_approver_token(client, upstream):
    upstream.handlers.append(lambda r: httpx.Response(200, json={"ok": True}) if r.url.path == "/tags/Valve" else None)
    p = _seed(client)
    r = await client.post(f"/v1/proposals/{p.id}/approve", headers=auth("tok-bob"))
    assert r.status_code == 200 and r.json()["status"] == "executed"
    gw = [c for c in upstream.calls if c.url.path == "/tags/Valve"][0]
    assert gw.headers["authorization"] == "Bearer tok-bob"  # approver's token, not a privileged one
    assert json.loads(gw.content) == 1
    again = await client.post(f"/v1/proposals/{p.id}/approve", headers=auth("tok-bob"))
    assert again.status_code == 409  # cannot execute twice


async def test_gateway_denial_marks_failed(client, upstream):
    upstream.handlers.append(lambda r: httpx.Response(403, json={"error": "Forbidden"}))
    p = _seed(client)
    r = await client.post(f"/v1/proposals/{p.id}/approve", headers=auth("tok-alice"))
    assert r.status_code == 403
    assert client.app.state.proposals.get(p.id).status == "failed"


async def test_kill_switch(settings, upstream, tmp_path):
    settings.execution_enabled = False
    http = httpx.AsyncClient(transport=httpx.MockTransport(upstream))
    app = create_app(settings, http=http)
    async with app.router.lifespan_context(app):
        async with httpx.AsyncClient(transport=httpx.ASGITransport(app=app), base_url="http://t") as c:
            p = app.state.proposals.create(tag="T", value=1, reason="r", observed=0, created_by="u")
            r = await c.post(f"/v1/proposals/{p.id}/approve", headers=auth())
            assert r.status_code == 403
            assert app.state.proposals.get(p.id).status == "pending"
            assert not [x for x in upstream.calls if x.url.path.startswith("/tags")]


async def test_distinct_approver(client, settings):
    settings.require_distinct_approver = True
    p = _seed(client, by="user:alice@x")
    r = await client.post(f"/v1/proposals/{p.id}/approve", headers=auth("tok-alice"))
    assert r.status_code == 403


async def test_reject(client):
    p = _seed(client)
    r = await client.post(f"/v1/proposals/{p.id}/reject", headers=auth("tok-bob"))
    assert r.json()["status"] == "rejected"
    assert (await client.post(f"/v1/proposals/{p.id}/reject", headers=auth("tok-bob"))).status_code == 409


async def test_chat_streams_sse(settings, upstream):
    async def fake_runner(ctx, history):
        assert ctx.identity.email == "alice@x" and history[-1]["content"] == "hi"
        yield {"type": "message", "content": "hello"}
        yield {"type": "done"}
    http = httpx.AsyncClient(transport=httpx.MockTransport(upstream))
    app = create_app(settings, http=http, runner=fake_runner)
    async with app.router.lifespan_context(app):
        async with httpx.AsyncClient(transport=httpx.ASGITransport(app=app), base_url="http://t") as c:
            r = await c.post("/v1/chat", json={"messages": [{"role": "user", "content": "hi"}]}, headers=auth())
            events = [json.loads(l[6:]) for l in r.text.splitlines() if l.startswith("data: ")]
            assert [e["type"] for e in events] == ["message", "done"]
            bad = await c.post("/v1/chat", json={"messages": []}, headers=auth())
            assert bad.status_code == 422
