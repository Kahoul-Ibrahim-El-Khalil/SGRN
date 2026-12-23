"""Agent: read-and-propose tools only. There is deliberately NO write tool."""
from __future__ import annotations

import json
from functools import lru_cache
from collections.abc import AsyncIterator
from dataclasses import dataclass
from typing import Any

import httpx
from langchain.agents import create_agent
from langchain_core.messages import AIMessage, ToolMessage
from langchain_core.tools import tool
from langchain_core.vectorstores import InMemoryVectorStore

from .clients import DatastoreClient, GatewayClient
from .config import Settings
from .identity import Identity
from .knowledge import retrieve
from .proposals import ProposalStore

SYSTEM_PROMPT = """You are an industrial plant assistant for a digital twin of an S7/OPC UA plant.
- Infer plant state ONLY from values you read with tools. Never guess or invent values or tag names.
- For procedures, limits and history, call search_documents first and cite the file path.
- You cannot write to the plant. If an action is warranted, call propose_action with a short
  justification; a human approves it separately. Never say an action was executed.
- Answer with: 1) observed state, 2) likely stage or fault and why, 3) proposed action (if any).
- If a tool returns an error (for example forbidden), report it plainly and do not work around it."""

TOOL_NAMES = (
    "search_documents", "keyword_search", "read_twin", "read_twin_many",
    "list_tags", "read_tag", "read_tags", "propose_action",
)


@dataclass
class AgentContext:
    settings: Settings
    identity: Identity
    vs: InMemoryVectorStore | None
    ds: DatastoreClient | None
    gw: GatewayClient | None
    proposals: ProposalStore


@lru_cache(maxsize=8)
def _cached_chat_model(provider: str, model: str, base_url: str | None, api_key: str | None, num_ctx: int):
    """Reuse the provider client/model object across agent requests."""
    if provider == "ollama":
        from langchain_ollama import ChatOllama
        kw: dict[str, Any] = {"model": model, "temperature": 0, "num_ctx": num_ctx}
        if base_url:
            kw["base_url"] = base_url
        return ChatOllama(**kw)
    from langchain_openai import ChatOpenAI
    if not (base_url and api_key):
        raise RuntimeError("llm_base_url and llm_api_key are required for provider=openai")
    return ChatOpenAI(model=model, base_url=base_url, api_key=api_key, temperature=0)


def make_chat_model(s: Settings):
    return _cached_chat_model(s.llm_provider, s.llm_model, s.llm_base_url, s.llm_api_key, s.num_ctx)


def _clip(obj: Any, limit: int) -> str:
    s = obj if isinstance(obj, str) else json.dumps(obj, default=str)
    return s if len(s) <= limit else s[:limit] + "...[truncated]"


def _err(exc: Exception) -> str:
    if isinstance(exc, httpx.HTTPStatusError):
        if exc.response.status_code == 401:
            return "ERROR: session expired or authentication failed (401)."
        if exc.response.status_code == 403:
            return "ERROR: forbidden; you are not allowed to read these documents (403)."
        if exc.response.status_code >= 500:
            return f"ERROR: datastore unavailable (upstream {exc.response.status_code})."
        return f"ERROR {exc.response.status_code} from upstream"
    return f"ERROR {type(exc).__name__}: {exc}"


def build_tools(ctx: AgentContext) -> list:
    lim = ctx.settings.max_tool_chars
    tok = ctx.identity.token

    @tool
    async def search_documents(query: str, k: int = 4) -> str:
        """Semantic search over plant manuals, reports and procedures. Returns text with source paths."""
        if ctx.vs is None:
            return "Knowledge base not available."
        try:
            hits = await retrieve(ctx.vs, ctx.ds, ctx.identity, query, k=k)
        except Exception as exc:  # noqa: BLE001
            return _err(exc)
        if not hits:
            return "No matching documents you are allowed to read."
        warning = next((h.metadata.get("retrieval_warning") for h in hits if h.metadata.get("retrieval_warning")), None)
        body = "\n\n".join(f"[{h.metadata.get('path', '?')}]\n{h.page_content}" for h in hits)
        return _clip((f"{warning}\n{body}" if warning else body), lim)

    @tool
    async def keyword_search(query: str, limit: int = 5) -> str:
        """Exact keyword search in the datastore (tag names, error codes, part numbers)."""
        if ctx.ds is None:
            return "Datastore not configured."
        try:
            hits = (await ctx.ds.search(tok, query, limit=limit)).get("hits", [])
        except Exception as exc:  # noqa: BLE001
            return _err(exc)
        return _clip([{"path": h.get("full_path"), "snippet": h.get("snippet")} for h in hits] or "No hits.", lim)

    @tool
    async def read_twin(path: str = "") -> str:
        """Read the live digital-twin snapshot under a path (e.g. 'DB1'); empty path lists the root."""
        if ctx.gw is None:
            return "Gateway not configured."
        try:
            return _clip(await ctx.gw.data(tok, path), lim)
        except Exception as exc:  # noqa: BLE001
            return _err(exc)

    @tool
    async def read_twin_many(paths: list[str]) -> str:
        """Read several digital-twin paths concurrently in one tool call."""
        if ctx.gw is None:
            return "Gateway not configured."
        try:
            return _clip(await ctx.gw.data_many(tok, paths), lim)
        except Exception as exc:  # noqa: BLE001
            return _err(exc)

    @tool
    async def read_tags(names: list[str]) -> str:
        """Read several discrete gateway tags concurrently in one tool call."""
        if ctx.gw is None:
            return "Gateway not configured."
        try:
            return _clip(await ctx.gw.tags_many(tok, names), lim)
        except Exception as exc:  # noqa: BLE001
            return _err(exc)

    @tool
    async def list_tags() -> str:
        """List discrete tags exposed by the gateway (name, table, type, address)."""
        if ctx.gw is None:
            return "Gateway not configured."
        try:
            return _clip(await ctx.gw.tags(tok), lim)
        except Exception as exc:  # noqa: BLE001
            return _err(exc)

    @tool
    async def read_tag(name: str) -> str:
        """Read the current value of one tag by name."""
        if ctx.gw is None:
            return "Gateway not configured."
        try:
            return _clip(await ctx.gw.tag(tok, name), lim)
        except Exception as exc:  # noqa: BLE001
            return _err(exc)

    @tool
    async def propose_action(tag: str, value: float | int | bool | str, reason: str) -> str:
        """Propose writing a value to a tag. Does NOT execute; a human must approve."""
        if ctx.gw is None:
            return "Gateway not configured; cannot propose actions."
        try:  # the tag must exist and be readable by this user: blocks invented tag names
            observed = await ctx.gw.tag(tok, tag)
        except Exception as exc:  # noqa: BLE001
            return f"Cannot propose: tag not readable. {_err(exc)}"
        p = ctx.proposals.create(tag=tag, value=value, reason=reason, observed=observed,
                                 created_by=ctx.identity.label)
        return f"Proposal {p.id} recorded and awaiting human approval."

    return [search_documents, keyword_search, read_twin, read_twin_many, list_tags, read_tag, read_tags, propose_action]


def _text(content: Any) -> str:
    if isinstance(content, str):
        return content
    if isinstance(content, list):
        return "".join(b.get("text", "") if isinstance(b, dict) else str(b) for b in content)
    return str(content)


async def stream_agent(ctx: AgentContext, history: list[dict[str, str]]) -> AsyncIterator[dict]:
    """Yield events: tool_call, tool_result, message, error, done. Node names are not relied on."""
    s = ctx.settings
    try:
        agent = create_agent(make_chat_model(s), build_tools(ctx), system_prompt=SYSTEM_PROMPT)
        cfg = {"recursion_limit": s.max_agent_steps * 2 + 1}
        async for update in agent.astream({"messages": history}, config=cfg, stream_mode="updates"):
            for payload in update.values():
                if not isinstance(payload, dict):
                    continue
                for msg in payload.get("messages", []) or []:
                    if isinstance(msg, AIMessage):
                        for tc in msg.tool_calls:
                            yield {"type": "tool_call", "id": tc["id"], "name": tc["name"], "args": tc["args"]}
                        text = _text(msg.content).strip()
                        if text and not msg.tool_calls:
                            yield {"type": "message", "content": text}
                    elif isinstance(msg, ToolMessage):
                        yield {"type": "tool_result", "id": msg.tool_call_id, "name": msg.name,
                               "content": _clip(_text(msg.content), s.max_tool_chars)}
    except Exception as exc:  # noqa: BLE001
        yield {"type": "error", "message": f"{type(exc).__name__}: {exc}"}
    yield {"type": "done"}
