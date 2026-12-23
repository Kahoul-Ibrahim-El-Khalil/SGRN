"""FastAPI app. create_app() takes injectable pieces so tests need no network or LLM."""
from __future__ import annotations

import asyncio
import json
from collections.abc import AsyncIterator, Callable
from contextlib import asynccontextmanager
from pathlib import Path
from typing import Literal

import httpx
from fastapi import Depends, FastAPI, HTTPException, Request
from fastapi.responses import StreamingResponse
from langchain_core.vectorstores import InMemoryVectorStore
from pydantic import BaseModel, Field
from starlette.staticfiles import StaticFiles

from .agent import AgentContext, stream_agent
from .clients import DatastoreClient, GatewayClient
from .config import Settings
from .identity import Identity, IdentityResolver, current_identity
from .knowledge import embed_query_cached, load_vectorstore, make_embeddings
from .proposals import ProposalStore


class ChatMessage(BaseModel):
    role: Literal["user", "assistant"]
    content: str = Field(min_length=1, max_length=8000)


class ChatRequest(BaseModel):
    messages: list[ChatMessage] = Field(min_length=1, max_length=40)


class KnowledgeSearchRequest(BaseModel):
    query: str = Field(min_length=1, max_length=2000)
    organisation: str | None = None
    domain: str | None = None
    path_prefix: str | None = None
    extension: str | None = None
    limit: int = Field(default=30, ge=1, le=100)
    offset: int = Field(default=0, ge=0, le=100000)


def create_app(settings: Settings | None = None, *, http: httpx.AsyncClient | None = None,
               runner: Callable[[AgentContext, list[dict]], AsyncIterator[dict]] = stream_agent,
               vectorstore=None) -> FastAPI:
    s = settings or Settings()
    config_file = Path(s.config_path)
    if config_file.is_file():
        try:
            saved = json.loads(config_file.read_text())
            if isinstance(saved, dict):
                for key in {"llm_provider", "llm_model", "llm_base_url", "embed_model", "num_ctx", "max_agent_steps", "execution_enabled"}:
                    if key in saved:
                        setattr(s, key, saved[key])
        except (OSError, ValueError):
            # Keep the service bootable; the status endpoint reports the live
            # values and an operator can replace the malformed file through
            # the authenticated config endpoint.
            pass

    @asynccontextmanager
    async def lifespan(app: FastAPI):
        client = http or httpx.AsyncClient(timeout=s.http_timeout_s, verify=s.verify_tls)
        app.state.http = client
        app.state.identity = IdentityResolver(s, client)
        app.state.ds = DatastoreClient(s.datastore_url, client) if s.datastore_url else None
        app.state.gw = GatewayClient(s.gateway_url, client) if s.gateway_url else None
        app.state.proposals = ProposalStore(s.proposals_db, s.proposal_ttl_s)
        if vectorstore is not None:
            app.state.vs = vectorstore
        elif Path(s.vstore_path).exists():
            app.state.vs = load_vectorstore(make_embeddings(s), s.vstore_path)
        else:
            # Keep an embeddings handle even before the legacy local snapshot
            # exists. This allows retrieval to use the datastore's pgvector
            # index; the local JSON store remains only a compatibility fallback.
            app.state.vs = InMemoryVectorStore(make_embeddings(s))
        dashboard = Path(s.dashboard_dir)
        app.state.dashboard_available = (dashboard / "index.html").is_file()
        yield
        if http is None:
            await client.aclose()

    app = FastAPI(title="SGRN prompt service", version="0.1.0", lifespan=lifespan)
    request_slots = asyncio.Semaphore(max(1, s.max_concurrent_requests))
    semantic_slots = asyncio.Semaphore(max(1, s.max_concurrent_semantic_searches))

    @app.get("/v1/health")
    async def health() -> dict:
        datastore_configured = bool(s.datastore_url)
        knowledge_ready = app.state.vs is not None and bool(s.embed_model)
        return {"status": "ok" if datastore_configured and knowledge_ready else "degraded",
                "ready": datastore_configured and knowledge_ready,
                "datastore": {"configured": datastore_configured, "url": s.datastore_url or ""},
                "gateway": {"configured": bool(s.gateway_url), "url": s.gateway_url or ""},
                "knowledge_base": {"configured": knowledge_ready, "embedding_model": s.embed_model,
                                   "backend": "datastore_pgvector" if datastore_configured else "local_snapshot"},
                "dashboard": app.state.dashboard_available,
                "execution_enabled": s.execution_enabled}

    async def _ollama_json(path: str, method: str = "GET") -> tuple[dict | None, str | None]:
        if s.llm_provider != "ollama":
            return None, None
        base = (s.llm_base_url or "http://127.0.0.1:11434").rstrip("/")
        try:
            r = await app.state.http.request(method, f"{base}{path}")
            if r.status_code >= 400:
                return None, f"HTTP {r.status_code}"
            return r.json(), None
        except (httpx.HTTPError, ValueError) as exc:
            return None, str(exc)

    @app.get("/v1/status")
    async def detailed_status(request: Request, ident: Identity = Depends(current_identity)) -> dict:
        del request, ident
        tags, tags_error = await _ollama_json("/api/tags")
        running, running_error = await _ollama_json("/api/ps")
        available = [m.get("name") for m in (tags or {}).get("models", [])]
        loaded = [m.get("name") for m in (running or {}).get("models", [])]
        loaded_match = s.llm_model in loaded or any(str(name).split(":", 1)[0] == s.llm_model.split(":", 1)[0] for name in loaded)
        available_match = s.llm_model in available or any(str(name).split(":", 1)[0] == s.llm_model.split(":", 1)[0] for name in available)
        state = "loaded" if loaded_match else "available" if available_match else "missing"
        if tags_error and running_error:
            state = "unreachable"
        return {"status": "ok" if state in {"loaded", "available"} else "degraded",
                "llm": {"provider": s.llm_provider, "model": s.llm_model, "state": state,
                        "available": available_match, "loaded": loaded_match,
                        "available_models": available[:100], "loaded_models": loaded[:100],
                        "error": tags_error or running_error},
                "embedding": {"model": s.embed_model, "configured": bool(s.embed_model)},
                "execution_enabled": s.execution_enabled}

    @app.get("/v1/config")
    async def get_config(ident: Identity = Depends(current_identity)) -> dict:
        del ident
        return {"llm_provider": s.llm_provider, "llm_model": s.llm_model, "llm_base_url": s.llm_base_url,
                "embed_model": s.embed_model, "num_ctx": s.num_ctx, "max_agent_steps": s.max_agent_steps,
                "execution_enabled": s.execution_enabled, "restart_required": False}

    @app.put("/v1/config")
    async def update_config(payload: dict, ident: Identity = Depends(current_identity)) -> dict:
        if not ident.is_platform_admin and ident.admin_level < 3:
            raise HTTPException(403, "platform administrator permission required")
        allowed = {"llm_provider", "llm_model", "llm_base_url", "embed_model", "num_ctx", "max_agent_steps", "execution_enabled"}
        unknown = sorted(set(payload) - allowed)
        if unknown:
            raise HTTPException(422, f"unsupported configuration keys: {', '.join(unknown)}")
        for key, value in payload.items():
            setattr(s, key, value)
        path = Path(s.config_path)
        try:
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(json.dumps({key: getattr(s, key) for key in allowed if key in payload}, indent=2) + "\n")
        except OSError as exc:
            raise HTTPException(500, f"could not persist configuration: {exc}") from exc
        return {"updated": sorted(payload), "restart_required": False, "config": {key: getattr(s, key) for key in allowed}}

    @app.post("/v1/llm/load")
    async def load_llm(ident: Identity = Depends(current_identity)) -> dict:
        if not ident.is_platform_admin and ident.admin_level < 3:
            raise HTTPException(403, "platform administrator permission required")
        if s.llm_provider != "ollama":
            raise HTTPException(409, "explicit LLM loading is only supported for Ollama")
        base = (s.llm_base_url or "http://127.0.0.1:11434").rstrip("/")
        try:
            response = await app.state.http.post(f"{base}/api/generate", json={"model": s.llm_model, "prompt": "", "stream": False, "keep_alive": "10m"})
            if response.status_code >= 400:
                raise HTTPException(502, f"Ollama returned HTTP {response.status_code}: {response.text[:300]}")
        except httpx.HTTPError as exc:
            raise HTTPException(503, f"Ollama unavailable: {exc}") from exc
        return {"loaded": True, "model": s.llm_model, "provider": s.llm_provider, "keep_alive": "10m"}

    @app.post("/v1/chat")
    async def chat(req: ChatRequest, ident: Identity = Depends(current_identity)):
        ctx = AgentContext(s, ident, app.state.vs, app.state.ds, app.state.gw, app.state.proposals)
        history = [m.model_dump() for m in req.messages]

        async def events() -> AsyncIterator[str]:
            async with request_slots:
                async for ev in runner(ctx, history):
                    yield f"data: {json.dumps(ev, default=str)}\n\n"

        return StreamingResponse(events(), media_type="text/event-stream",
                                 headers={"Cache-Control": "no-cache", "X-Accel-Buffering": "no"})

    @app.post("/v1/knowledge/search")
    async def knowledge_search(req: KnowledgeSearchRequest, ident: Identity = Depends(current_identity)) -> dict:
        """Generate the query embedding and delegate permission-aware retrieval to the datastore."""
        if s.semantic_enabled_file:
            try:
                if Path(s.semantic_enabled_file).read_text().strip() == "0":
                    raise HTTPException(503, "semantic search is disabled by the platform operator")
            except FileNotFoundError:
                pass
        if app.state.ds is None:
            raise HTTPException(503, "datastore is not configured")
        try:
            async with request_slots, semantic_slots:
                embedding = await embed_query_cached(app.state.vs, req.query)
                return await app.state.ds.search(
                    ident.token,
                    req.query,
                    mode="semantic",
                    limit=req.limit,
                    offset=req.offset,
                    organisation=req.organisation,
                    domain=req.domain,
                    path_prefix=req.path_prefix,
                    embedding=embedding,
                )
        except httpx.HTTPStatusError as exc:
            # Preserve the upstream status and a safe diagnostic. This prevents
            # every indexing/schema/model problem from becoming an opaque 502.
            status = exc.response.status_code if exc.response.status_code in {400, 401, 403, 404, 409, 422, 429, 500, 503} else 502
            detail = exc.response.text[:500] or "datastore returned no diagnostic"
            raise HTTPException(status, detail=f"semantic search upstream {exc.response.status_code}: {detail}") from exc
        except httpx.HTTPError as exc:
            raise HTTPException(503, f"semantic search datastore unavailable: {type(exc).__name__}") from exc
        except Exception as exc:
            raise HTTPException(503, f"embedding provider unavailable: {type(exc).__name__}: {exc}") from exc

    def _visible(ident: Identity, created_by: str) -> bool:
        return ident.is_platform_admin or ident.admin_level >= 2 or created_by == ident.label

    @app.get("/v1/proposals")
    async def list_proposals(status: str | None = None, ident: Identity = Depends(current_identity)) -> dict:
        items = app.state.proposals.list(status=status)
        return {"proposals": [p.to_dict() for p in items if _visible(ident, p.created_by)]}

    @app.get("/v1/proposals/{pid}")
    async def get_proposal(pid: str, ident: Identity = Depends(current_identity)) -> dict:
        p = app.state.proposals.get(pid)
        if not p or not _visible(ident, p.created_by):
            raise HTTPException(404, "proposal not found")
        return p.to_dict()

    @app.post("/v1/proposals/{pid}/reject")
    async def reject(pid: str, ident: Identity = Depends(current_identity)) -> dict:
        p = app.state.proposals.reject(pid, ident.label)
        if not p:
            raise HTTPException(409, "proposal is not pending (decided, expired or unknown)")
        return p.to_dict()

    @app.post("/v1/proposals/{pid}/approve")
    async def approve(pid: str, ident: Identity = Depends(current_identity)) -> dict:
        if not s.execution_enabled:
            raise HTTPException(403, "execution is disabled on this deployment")
        if app.state.gw is None:
            raise HTTPException(503, "gateway not configured")
        existing = app.state.proposals.get(pid)
        if not existing:
            raise HTTPException(404, "proposal not found")
        if s.require_distinct_approver and existing.created_by == ident.label:
            raise HTTPException(403, "approver must differ from proposer")
        p = app.state.proposals.claim(pid, ident.label)
        if not p:
            raise HTTPException(409, "proposal is not pending (decided, expired or unknown)")
        try:  # executed with the APPROVER's token: the gateway policy decides if it is allowed
            result = await app.state.gw.write_tag(ident.token, p.tag, p.value)
            return app.state.proposals.finish(pid, True, result).to_dict()
        except httpx.HTTPStatusError as exc:
            out = app.state.proposals.finish(pid, False, {"status": exc.response.status_code})
            raise HTTPException(exc.response.status_code if exc.response.status_code in (401, 403) else 502,
                                detail={"proposal": out.to_dict()}) from exc
        except httpx.HTTPError as exc:
            out = app.state.proposals.finish(pid, False, {"error": str(exc)})
            raise HTTPException(502, detail={"proposal": out.to_dict()}) from exc

    # Mount last so the API routes above always win.  StaticFiles(html=True)
    # serves index.html for the dashboard root and supports the React SPA's
    # client-side fallback without requiring a second static web server.
    dashboard = Path(s.dashboard_dir)
    if (dashboard / "index.html").is_file():
        app.mount("/", StaticFiles(directory=dashboard, html=True), name="dashboard")

    return app
