import httpx
import pytest
from langchain_core.documents import Document
from langchain_core.embeddings import DeterministicFakeEmbedding
from langchain_core.vectorstores import InMemoryVectorStore

from sgrn_prompt.clients import DatastoreClient
from sgrn_prompt.identity import Identity
from sgrn_prompt.knowledge import retrieve


def ident(token="alice-token"):
    return Identity("1", "alice@example.test", "acme", "plant", 0, False, "user", token)


def vectorstore():
    vs = InMemoryVectorStore(DeterministicFakeEmbedding(size=32))
    vs.add_documents([Document(page_content="local fallback procedure", metadata={"path": "local.md"})])
    return vs


def datastore(handler):
    return DatastoreClient("http://datastore", httpx.AsyncClient(transport=httpx.MockTransport(handler)))


@pytest.mark.asyncio
async def test_semantic_hit_is_hydrated_through_chunk_endpoint():
    calls = []

    def handler(req):
        calls.append(req)
        if req.url.path == "/api/v1/search":
            return httpx.Response(200, json={"hits": [{"file_id": 7, "chunk_id": 42, "full_path": "flare.md"}]})
        if req.url.path == "/api/v1/search/chunks":
            return httpx.Response(200, json=[
                {"chunk_id": 42, "file_id": 7, "content_text": "1.05 bar nominal flare header pressure"},
            ])
        raise AssertionError(req.url)

    hits = await retrieve(vectorstore(), datastore(handler), ident(), "flare", k=1)
    assert len(hits) == 1
    assert hits[0].page_content.startswith("1.05 bar")
    assert [r.url.path for r in calls] == ["/api/v1/search", "/api/v1/search/chunks"]


@pytest.mark.asyncio
async def test_forbidden_chunk_is_not_returned():
    def handler(req):
        if req.url.path == "/api/v1/search":
            return httpx.Response(200, json={"hits": [{"file_id": 7, "chunk_id": 42, "full_path": "restricted.md"}]})
        if req.url.path == "/api/v1/search/chunks":
            return httpx.Response(200, json=[])  # ACL filtered out the forbidden chunk
        raise AssertionError(req.url)

    assert await retrieve(vectorstore(), datastore(handler), ident(), "restricted", k=1) == []


@pytest.mark.asyncio
async def test_unauthorized_search_propagates():
    def handler(req):
        return httpx.Response(401, json={"error": "expired"})

    with pytest.raises(httpx.HTTPStatusError) as exc:
        await retrieve(vectorstore(), datastore(handler), ident(), "flare")
    assert exc.value.response.status_code == 401


@pytest.mark.asyncio
async def test_connection_error_uses_local_fallback():
    def handler(req):
        raise httpx.ConnectError("offline", request=req)

    hits = await retrieve(vectorstore(), datastore(handler), ident(), "fallback", k=1)
    assert len(hits) == 1
    assert "local fallback" in hits[0].page_content
    assert "Datastore unavailable" in hits[0].metadata["retrieval_warning"]


@pytest.mark.asyncio
async def test_query_embedding_is_computed_once():
    class CountingEmbedding(DeterministicFakeEmbedding):
        calls: int = 0

        def embed_query(self, text: str) -> list[float]:
            self.calls += 1
            return super().embed_query(text)

    embeddings = CountingEmbedding(size=32)
    vs = InMemoryVectorStore(embeddings)
    vs.add_documents([Document(page_content="local fallback procedure", metadata={"path": "local.md"})])

    def handler(req):
        return httpx.Response(200, json={"hits": []})

    assert await retrieve(vs, datastore(handler), ident(), "embedding-computed-once") == []
    assert embeddings.calls == 1
