"""Vector store, indexing, and permission-aware retrieval."""
from __future__ import annotations

from pathlib import Path
import asyncio
import logging
import time
from collections import OrderedDict

import httpx
from langchain_core.documents import Document
from langchain_core.vectorstores import InMemoryVectorStore
from langchain_ollama import OllamaEmbeddings
from langchain_text_splitters import RecursiveCharacterTextSplitter

from .clients import DatastoreClient
from .config import Settings
from .identity import Identity


logger = logging.getLogger(__name__)
_EMBED_CACHE: OrderedDict[tuple[str, str], tuple[float, list[float]]] = OrderedDict()
_EMBED_CACHE_TTL_S = 300.0
_EMBED_CACHE_MAX = 512


class DatastoreServiceError(httpx.HTTPStatusError):
    """The datastore responded with a server-side failure."""


def make_embeddings(s: Settings) -> OllamaEmbeddings:
    return OllamaEmbeddings(model=s.embed_model)


async def embed_query_cached(vs: InMemoryVectorStore, query: str) -> list[float]:
    """Reuse recent query embeddings without sharing data across models."""
    embeddings = vs.embeddings
    model = str(getattr(embeddings, "model", type(embeddings).__name__))
    key = (model, " ".join(query.casefold().split()))
    now = time.monotonic()
    cached = _EMBED_CACHE.get(key)
    if cached and cached[0] > now:
        _EMBED_CACHE.move_to_end(key)
        return list(cached[1])
    vector = await asyncio.to_thread(embeddings.embed_query, query)
    _EMBED_CACHE[key] = (now + _EMBED_CACHE_TTL_S, list(vector))
    _EMBED_CACHE.move_to_end(key)
    while len(_EMBED_CACHE) > _EMBED_CACHE_MAX:
        _EMBED_CACHE.popitem(last=False)
    return list(vector)


def load_vectorstore(embeddings, path: str) -> InMemoryVectorStore:
    if Path(path).exists():
        return InMemoryVectorStore.load(path, embeddings)
    return InMemoryVectorStore(embeddings)


def save_vectorstore(vs: InMemoryVectorStore, path: str) -> None:
    vs.dump(path)


def _splitter() -> RecursiveCharacterTextSplitter:
    return RecursiveCharacterTextSplitter(chunk_size=1200, chunk_overlap=150)


def index_local_dir(root: str, vs: InMemoryVectorStore,
                    exts: tuple[str, ...] = (".md", ".txt", ".rst")) -> tuple[int, int]:
    """Unscoped local documents (no file_id). Only retrievable when no datastore is configured."""
    docs = [Document(page_content=p.read_text(encoding="utf-8", errors="ignore"),
                     metadata={"source": "local", "path": str(p)})
            for p in Path(root).rglob("*") if p.is_file() and p.suffix.lower() in exts]
    chunks = _splitter().split_documents(docs)
    if chunks:
        vs.add_documents(chunks)
    return len(docs), len(chunks)


async def index_datastore(ds: DatastoreClient, token: str, queries: list[str],
                          vs: InMemoryVectorStore, *, per_query: int = 25,
                          domain: str | None = None) -> tuple[int, int]:
    """Embed extracted text of datastore files found by broad keyword queries.
    Run with a service-account token that can read the domain being indexed."""
    seen: set[int] = set()
    docs: list[Document] = []
    for q in queries:
        resp = await ds.search(token, q, limit=per_query, domain=domain)
        for hit in resp.get("hits", []):
            fid = int(hit["file_id"])
            if fid in seen:
                continue
            seen.add(fid)
            doc = await ds.document(token, fid)
            text = doc.get("content_text", "")
            if text.strip():
                docs.append(Document(page_content=text, metadata={
                    "source": "datastore", "file_id": fid,
                    "path": doc.get("full_path", ""), "domain": doc.get("domain", "")}))
    chunks = _splitter().split_documents(docs)
    if chunks:
        vs.add_documents(chunks)
    return len(docs), len(chunks)


async def retrieve(vs: InMemoryVectorStore, ds: DatastoreClient | None, ident: Identity,
                   query: str, k: int = 4) -> list[Document]:
    """Semantic search that never returns a chunk the caller cannot read.

    Datastore-backed candidates are searched and hydrated through the datastore
    with the CALLER's token, so its ACLs are authoritative. Chunks without a
    file_id are allowed only when no datastore is configured, or as a marked
    local fallback when a configured datastore is temporarily unreachable."""
    # Datastore is the authoritative semantic index when it has been
    # populated. The embedding worker/API boundary keeps model execution out
    # of the C++ datastore process while PostgreSQL owns vector search and ACLs.
    fallback_warning: str | None = None
    if ds is not None:
        try:
            embedding = await embed_query_cached(vs, query)
            response = await ds.search(ident.token, query, mode="semantic", limit=k * 4, embedding=embedding)
            hits = response.get("hits", [])
            # A successful semantic search is authoritative. Do not resurrect
            # stale local documents when it has no permitted/current hits.
            if not hits:
                return []
            if hits:
                out: list[Document] = []
                seen: set[int] = set()
                chunk_ids = [int(hit["chunk_id"]) for hit in hits if hit.get("chunk_id") and int(hit["chunk_id"]) > 0]
                chunks_by_id = await ds.chunks(ident.token, chunk_ids)
                for hit in hits:
                    file_id = int(hit["file_id"])
                    chunk_id = hit.get("chunk_id")
                    if chunk_id is not None and int(chunk_id) > 0:
                        # The datastore batch endpoint already applies ACLs;
                        # missing chunks represent a concurrent revoke/delete.
                        chunk = chunks_by_id.get(int(chunk_id))
                        if chunk is None:
                            continue
                        text = chunk.get("content_text", "")
                    else:
                        text = ""
                    if file_id in seen and not text:
                        continue
                    seen.add(file_id)
                    if not text:
                        content = await ds.document(ident.token, file_id, full=False)
                        text = content.get("content_text", "")
                    if text:
                        out.append(Document(page_content=text, metadata={"source": "datastore", "file_id": file_id,
                                                                            "path": hit.get("full_path", ""),
                                                                            "chunk_id": hit.get("chunk_id"),
                                                                            "retrieval_method": hit.get("retrieval_method", "semantic_vector"),
                                                                            "extractor_version": hit.get("extractor_version"),
                                                                            "semantic_status": hit.get("semantic_status"),
                                                                            "embedding_model": hit.get("semantic_embedding_model"),
                                                                            "semantic_chunk_count": hit.get("semantic_chunk_count"),
                                                                            "semantic_indexed_at": hit.get("semantic_indexed_at")}))
                    if len(out) >= k:
                        break
                return out
        except httpx.HTTPStatusError as exc:
            if exc.response.status_code in (401, 403):
                # Authentication and authorization failures must be visible to
                # the tool; treating them as an empty corpus is unsafe.
                raise
            if exc.response.status_code >= 500:
                logger.warning("datastore semantic search failed with upstream status %s", exc.response.status_code)
                raise DatastoreServiceError(
                    f"datastore semantic search failed with status {exc.response.status_code}",
                    request=exc.request,
                    response=exc.response,
                ) from exc
            raise
        except (httpx.ConnectError, httpx.ConnectTimeout, httpx.ReadTimeout, httpx.NetworkError) as exc:
            logger.warning("datastore semantic search unavailable (%s); trying local fallback", type(exc).__name__)
            # A deployment may have the prompt-local index while the optional
            # datastore semantic index is unavailable. Only this class of
            # failure is eligible for fallback.
            fallback_warning = f"Datastore unavailable ({type(exc).__name__}); showing local fallback results."

    candidates = vs.similarity_search(query, k=k * 4)
    file_ids = sorted({int(d.metadata["file_id"]) for d in candidates if "file_id" in d.metadata})
    allowed: set[int] = set()
    if file_ids:
        if ds is None:
            return []  # datastore-backed chunks but no way to verify access: deny
        allowed = await ds.allowed_file_ids(ident.token, file_ids)
    out: list[Document] = []
    for d in candidates:
        fid = d.metadata.get("file_id")
        if fid is None:
            if ds is None or fallback_warning is not None:
                if fallback_warning:
                    d.metadata["retrieval_warning"] = fallback_warning
                out.append(d)
        elif int(fid) in allowed:
            if fallback_warning:
                d.metadata["retrieval_warning"] = fallback_warning
            out.append(d)
        if len(out) >= k:
            break
    return out
