"""Agent: read-and-propose tools only. There is deliberately NO write tool."""
from __future__ import annotations

import asyncio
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
from .guardrails import fence_untrusted, validate_tag_proposal
from .identity import Identity
from .knowledge import retrieve
from .profiles import PromptProfile, get_profile
from .proposals import ProposalStore

SYSTEM_PROMPT = get_profile(None).system_prompt

TOOL_NAMES = (
    "search_documents", "keyword_search", "read_twin", "read_twin_many",
    "list_tags", "read_tag", "read_tags", "read_alarms", "propose_action",
)


@dataclass
class AgentContext:
    settings: Settings
    identity: Identity
    vs: InMemoryVectorStore | None
    ds: DatastoreClient | None
    gw: GatewayClient | None
    proposals: ProposalStore
    profile: PromptProfile | None = None
    cancel_event: asyncio.Event | None = None


@lru_cache(maxsize=8)
def _cachedChatModel(provider: str, model: str, base_url: str | None, api_key: str | None, num_ctx: int):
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
    return _cachedChatModel(s.llm_provider, s.llm_model, s.llm_base_url, s.llm_api_key, s.num_ctx)


def _clip(t_obj: Any, t_limit: int) -> str:
    s = t_obj if isinstance(t_obj, str) else json.dumps(t_obj, default=str)
    return s if len(s) <= t_limit else s[:t_limit] + "...[truncated]"


def _err(t_exc: Exception) -> str:
    if isinstance(t_exc, httpx.HTTPStatusError):
        if t_exc.response.status_code == 401:
            return "ERROR: session expired or authentication failed (401)."
        if t_exc.response.status_code == 403:
            return "ERROR: forbidden; you are not allowed to read these documents (403)."
        if t_exc.response.status_code >= 500:
            return f"ERROR: datastore unavailable (upstream {t_exc.response.status_code})."
        return f"ERROR {t_exc.response.status_code} from upstream"
    return f"ERROR {type(t_exc).__name__}: {t_exc}"


def build_tools(ctx: AgentContext) -> list:
    lim = ctx.settings.max_tool_chars
    timeout = max(0.5, ctx.settings.tool_timeout_s)
    tok = ctx.identity.token
    profile = ctx.profile or get_profile(None)

    async def _runWithTimeout(t_coro):
        return await asyncio.wait_for(t_coro, timeout=timeout)

    @tool
    async def search_documents(query: str, k: int = 4) -> str:
        """Semantic search over plant manuals, reports and procedures. Returns text with source paths."""
        if ctx.vs is None:
            return "Knowledge base not available."
        try:
            hits = await _runWithTimeout(retrieve(ctx.vs, ctx.ds, ctx.identity, query, k=k))
        except asyncio.TimeoutError:
            return f"ERROR: search_documents timed out after {timeout:.1f}s."
        except Exception as exc:  # noqa: BLE001
            return _err(exc)
        if not hits:
            return "No matching documents you are allowed to read."
        warning = next((h.metadata.get("retrieval_warning") for h in hits if h.metadata.get("retrieval_warning")), None)
        body = "\n\n".join(
            fence_untrusted(str(h.metadata.get("path", "?")), h.page_content) for h in hits
        )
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
    async def read_alarms() -> str:
        """Read active plant alarms from the gateway, if the endpoint is available."""
        if ctx.gw is None:
            return "Gateway not configured."
        try:
            return _clip(await _runWithTimeout(ctx.gw.alarms(tok)), lim)
        except asyncio.TimeoutError:
            return f"ERROR: read_alarms timed out after {timeout:.1f}s."
        except Exception as exc:  # noqa: BLE001
            return _err(exc)

    @tool
    async def propose_action(tag: str, value: float | int | bool | str, reason: str) -> str:
        """Propose writing a value to a tag. Does NOT execute; a human must approve."""
        if ctx.gw is None:
            return "Gateway not configured; cannot propose actions."
        try:  # the tag must exist and be readable by this user: blocks invented tag names
            observed = await _runWithTimeout(ctx.gw.tag(tok, tag))
        except asyncio.TimeoutError:
            return f"Cannot propose: reading tag '{tag}' timed out after {timeout:.1f}s."
        except Exception as exc:  # noqa: BLE001
            return f"Cannot propose: tag not readable. {_err(exc)}"
        validation = validate_tag_proposal(tag, observed, value)
        if not validation["approved"]:
            return (
                f"Cannot propose: {validation['violated_rule']} — {validation['explanation']}"
            )
        p = ctx.proposals.create(
            tag=tag,
            value=value,
            reason=reason,
            observed=observed,
            created_by=ctx.identity.label,
            validation=validation,
            pre_value=validation["pre_value"],
        )
        return f"Proposal {p.id} recorded (validated T1, pre_value={validation['pre_value']!r}) and awaiting human approval."

    all_tools = [
        search_documents, keyword_search, read_twin, read_twin_many,
        list_tags, read_tag, read_tags, read_alarms, propose_action,
    ]
    allowed = set(profile.allowed_tools)
    return [t for t in all_tools if t.name in allowed]


def _text(t_content: Any) -> str:
    if isinstance(t_content, str):
        return t_content
    if isinstance(t_content, list):
        return "".join(b.get("text", "") if isinstance(b, dict) else str(b) for b in t_content)
    return str(t_content)


async def stream_agent(ctx: AgentContext, history: list[dict[str, str]]) -> AsyncIterator[dict]:
    """Yield events: tool_call, tool_result, message, error, cancelled, done."""
    s = ctx.settings
    profile = ctx.profile or get_profile(None)
    try:
        agent = create_agent(make_chat_model(s), build_tools(ctx), system_prompt=profile.system_prompt)
        cfg = {"recursion_limit": s.max_agent_steps * 2 + 1}
        async for update in agent.astream({"messages": history}, config=cfg, stream_mode="updates"):
            if ctx.cancel_event is not None and ctx.cancel_event.is_set():
                yield {"type": "cancelled", "reason": "client_disconnected"}
                yield {"type": "done"}
                return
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
    except asyncio.CancelledError:
        yield {"type": "cancelled", "reason": "cancelled"}
        yield {"type": "done"}
        return
    except Exception as exc:  # noqa: BLE001
        yield {"type": "error", "message": f"{type(exc).__name__}: {exc}"}
    yield {"type": "done"}
