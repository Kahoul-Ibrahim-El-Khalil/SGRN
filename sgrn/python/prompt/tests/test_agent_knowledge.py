import httpx
from langchain_core.documents import Document
from langchain_core.embeddings import DeterministicFakeEmbedding
from langchain_core.language_models.fake_chat_models import GenericFakeChatModel
from langchain_core.messages import AIMessage
from langchain_core.vectorstores import InMemoryVectorStore

import sgrn_prompt.agent as agent_mod
from sgrn_prompt.agent import TOOL_NAMES, AgentContext, build_tools, stream_agent
from sgrn_prompt.clients import DatastoreClient, GatewayClient
from sgrn_prompt.config import Settings
from sgrn_prompt.identity import Identity
from sgrn_prompt.knowledge import retrieve
from sgrn_prompt.proposals import ProposalStore


def ident(token="tok"):
    return Identity("1", "a@x", "o", "d", 0, False, "user", token)


def make_vs():
    vs = InMemoryVectorStore(DeterministicFakeEmbedding(size=32))
    vs.add_documents([
        Document(page_content="flare blockage procedure", metadata={"file_id": 1, "path": "/a.pdf"}),
        Document(page_content="flare secret shutdown codes", metadata={"file_id": 2, "path": "/secret.pdf"}),
    ])
    return vs


def ds_with(handler):
    return DatastoreClient("http://ds", httpx.AsyncClient(transport=httpx.MockTransport(handler)))


async def test_retrieval_batch_access_filters_unreadable():
    seen = {}
    def h(req):
        seen[req.url.path] = req.headers["authorization"]
        if req.url.path == "/api/v1/search":
            return httpx.Response(200, json={"hits": [
                {"file_id": 1, "chunk_id": 11, "full_path": "flare.md"},
                {"file_id": 2, "chunk_id": 22, "full_path": "secret.md"},
            ]})
        if req.url.path == "/api/v1/search/chunks":
            # The datastore's batch ACL omits chunks the caller cannot read.
            return httpx.Response(200, json=[
                {"chunk_id": 11, "file_id": 1, "content_text": "flare blockage procedure"},
            ])
        raise AssertionError(req.url)
    docs = await retrieve(make_vs(), ds_with(h), ident("alice-token"), "flare", k=4)
    assert {d.metadata["file_id"] for d in docs} == {1}
    assert seen == {
        "/api/v1/search": "Bearer alice-token",
        "/api/v1/search/chunks": "Bearer alice-token",
    }  # verified with the caller's token


async def test_retrieval_fallback_probe_when_batch_endpoint_missing():
    def h(req):
        if req.url.path == "/api/v1/search":
            raise httpx.ConnectError("offline", request=req)
        if req.url.path == "/api/v1/search/access":
            return httpx.Response(404)
        if req.url.path == "/api/v1/search/document":
            return httpx.Response(200 if req.url.params["file_id"] == "1" else 403, json={})
        raise AssertionError(req.url)
    docs = await retrieve(make_vs(), ds_with(h), ident(), "flare", k=4)
    assert {d.metadata["file_id"] for d in docs} == {1}


async def test_retrieval_denies_datastore_chunks_without_datastore():
    assert await retrieve(make_vs(), None, ident(), "flare") == []


async def test_local_chunks_only_when_no_datastore():
    vs = InMemoryVectorStore(DeterministicFakeEmbedding(size=32))
    vs.add_documents([Document(page_content="local note", metadata={"path": "/n.md"})])
    assert len(await retrieve(vs, None, ident(), "note")) == 1
    assert await retrieve(vs, ds_with(lambda r: httpx.Response(200, json={"allowed": []})), ident(), "note") == []


def ctx_for(tmp_path, gw_handler):
    s = Settings(proposals_db=str(tmp_path / "p.db"))
    gw = GatewayClient("http://gw", httpx.AsyncClient(transport=httpx.MockTransport(gw_handler)))
    return AgentContext(s, ident(), None, None, gw, ProposalStore(s.proposals_db, 60))


def test_no_write_tool_exists(tmp_path):
    ctx = ctx_for(tmp_path, lambda r: httpx.Response(200, json={}))
    names = {t.name for t in build_tools(ctx)}
    assert names == set(TOOL_NAMES)
    assert not any("write" in n or "execute" in n for n in names)


async def test_propose_action_requires_existing_readable_tag(tmp_path):
    def gw(req):
        return httpx.Response(200, json=0.5) if req.url.path == "/tags/Valve" else httpx.Response(404, json={})
    ctx = ctx_for(tmp_path, gw)
    propose = {t.name: t for t in build_tools(ctx)}["propose_action"]
    bad = await propose.ainvoke({"tag": "Invented", "value": 1, "reason": "x"})
    assert "Cannot propose" in bad and ctx.proposals.list() == []
    ok = await propose.ainvoke({"tag": "Valve", "value": 0, "reason": "close it"})
    assert "awaiting human approval" in ok
    p = ctx.proposals.list()[0]
    assert p.status == "pending" and p.observed == 0.5 and p.created_by == "user:a@x"


class ToolFake(GenericFakeChatModel):
    def bind_tools(self, tools, **kwargs):
        return self


async def test_stream_agent_events(tmp_path, monkeypatch):
    ctx = ctx_for(tmp_path, lambda r: httpx.Response(200, json={"DB1": {"pressure": 9.1}}))
    msgs = iter([
        AIMessage(content="", tool_calls=[{"name": "read_twin", "args": {"path": "DB1"}, "id": "c1"}]),
        AIMessage(content="Pressure is 9.1."),
    ])
    monkeypatch.setattr(agent_mod, "make_chat_model", lambda s: ToolFake(messages=msgs))
    events = [e async for e in stream_agent(ctx, [{"role": "user", "content": "state?"}])]
    types = [e["type"] for e in events]
    assert types == ["tool_call", "tool_result", "message", "done"]
    assert events[0]["name"] == "read_twin" and "9.1" in events[1]["content"]
