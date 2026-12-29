"""Settings. Every key is an env var prefixed SGRN_PROMPT_ (or in a .env file)."""
from __future__ import annotations

from typing import Literal

from pydantic_settings import BaseSettings, SettingsConfigDict


class Settings(BaseSettings):
    model_config = SettingsConfigDict(env_prefix="SGRN_PROMPT_", env_file=".env", extra="ignore")

    # --- server
    host: str = "127.0.0.1"
    port: int = 8099

    # --- peers (both optional: the service must run with either one, or both)
    datastore_url: str | None = None
    gateway_url: str | None = None
    http_timeout_s: float = 15.0
    verify_tls: bool = True

    # --- identity
    # datastore: validate Bearer tokens against the datastore (production).
    # static:    tokens come from static_tokens_json (tests / offline dev ONLY).
    identity_provider: Literal["datastore", "static"] = "datastore"
    introspect_ttl_s: float = 30.0
    static_tokens_json: str = "{}"

    # --- LLM
    llm_provider: Literal["ollama", "openai"] = "ollama"
    llm_model: str = "qwen3:8b"
    llm_base_url: str | None = None  # required for provider=openai
    llm_api_key: str | None = None
    config_path: str = "sgrn_prompt_config.json"
    num_ctx: int = 8192
    max_agent_steps: int = 8
    max_tool_chars: int = 2500
    tool_timeout_s: float = 15.0
    max_concurrent_requests: int = 2
    max_concurrent_semantic_searches: int = 1
    harness_db: str = "sgrn_harness.sqlite3"

    # --- RAG
    embed_model: str = "bge-m3"
    vstore_path: str = "sgrn_vectors.json"
    semantic_enabled_file: str = ""

    # --- dashboard
    # The prompt process serves the built React artifact.  Keep the directory
    # configurable so standalone and systemd deployments can choose their own
    # data root without changing the Python package.
    dashboard_dir: str = "dashboard"

    # --- proposals / execution
    proposals_db: str = "sgrn_proposals.sqlite3"
    proposal_ttl_s: int = 900
    require_distinct_approver: bool = False
    # Kill switch. While False, approving a proposal is refused (read-only phases).
    execution_enabled: bool = False
