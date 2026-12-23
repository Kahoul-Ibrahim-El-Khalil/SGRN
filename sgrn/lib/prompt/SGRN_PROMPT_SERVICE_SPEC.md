# SGRN Prompt Service: Specific Spec (supersedes Phase 3 and Phase 4 of the plan)

Companion files:

- `SGRN_UNIFICATION_PLAN.md`: meta prompt and overall phases (still valid; use its
  Section 1 meta prompt with this file).
- The working Python implementation is under `sgrn/python/prompt`; its tests
  are in `sgrn/python/prompt/tests`.

---

## 1. Decision: what kind of server is the prompt endpoint?

**A separate Python process (FastAPI + uvicorn). Not a C++ server, and not a
server with its own embedded dashboard.**

Why Python:

- The agent loop, retrieval and model clients (LangChain, Ollama, OpenAI-compatible
  providers) are Python-first. Reimplementing them in C++ costs weeks and gives no
  speed benefit: the time is spent in the LLM, not in HTTP handling.
- It is the same boundary you already use for ML tooling: C++ on the data path,
  Python for agent and evaluation code, joined by plain HTTP.

Why no embedded dashboard in the prompt service:

- The datastore React dashboard already has auth, routing, admin gating and the
  embedded-asset build. The `/prompt` page goes there (Section 6).
- A second embedded UI would mean a third frontend build and a second session
  model. Standalone, the prompt service offers FastAPI's built-in `/docs` page
  and `curl`; a tiny static page can be added later if needed.

Deployment shape: `python -m sgrn_prompt serve` behind the same reverse proxy as
the other components, mounted at `/prompt-api/`. Ollama (or a hosted provider)
runs as its own process. The prompt service is stateless apart from a SQLite
proposals file and a vector-store file.

Independence: it starts with only a gateway, only a datastore, or both. With
neither it still starts and reports that through `/v1/health`.

---

## 2. What the skeleton already does (tested with mocks)

| Module         | Responsibility                                                                                                                                             |
| -------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `config.py`    | all settings, env prefix `SGRN_PROMPT_`                                                                                                                    |
| `identity.py`  | Bearer token to `Identity`, validated by the datastore, TTL cache, fallback to `/api/v1/query/user/info` when `/api/v1/auth/introspect` does not exist yet |
| `clients.py`   | async datastore and gateway clients; every call takes the caller's token                                                                                   |
| `proposals.py` | SQLite queue; atomic pending-to-approved claim; expiry                                                                                                     |
| `knowledge.py` | vector store, indexing, permission-aware `retrieve()`                                                                                                      |
| `agent.py`     | six read-and-propose tools, streaming events; no write tool                                                                                                |
| `api.py`       | `/v1/health`, `/v1/chat` (SSE), `/v1/proposals...`                                                                                                         |

Tests prove: no write tool exists; the agent cannot propose an invented tag;
approval executes with the **approver's** token; a proposal cannot execute twice;
the kill switch blocks all execution; unreadable files are never returned by
retrieval.

**Not verified (you must check against the real system):** a real Ollama model's
tool-calling behavior, the datastore's actual `introspect` and `search`
responses, the gateway's write path, and SSE through your reverse proxy.

---

## 3. HTTP contract (all endpoints need `Authorization: Bearer <token>` except health)

`GET /v1/health` returns
`{"status":"ok","datastore":bool,"gateway":bool,"knowledge_base":bool,"execution_enabled":bool}`.

`POST /v1/chat` request:

```json
{ "messages": [{ "role": "user", "content": "What stage is the flare in?" }] }
```

Limits: 1 to 40 messages, each 1 to 8000 characters. Response is
`text/event-stream`; each frame is `data: <json>\n\n` with one of:

```json
{"type":"tool_call","id":"c1","name":"read_twin","args":{"path":"DB1"}}
{"type":"tool_result","id":"c1","name":"read_twin","content":"..."}
{"type":"message","content":"final answer text"}
{"type":"error","message":"..."}
{"type":"done"}
```

The stream always ends with `done`, including after an `error`.

`GET /v1/proposals?status=pending` returns `{"proposals":[Proposal,...]}`.
A caller sees their own proposals; admin level 2 or higher sees all.

`GET /v1/proposals/{id}` returns a Proposal or 404.

`POST /v1/proposals/{id}/approve` and `/reject`:

- 200 with the updated Proposal.
- 403 execution disabled, or approver must differ from proposer, or the gateway
  denied the write (the proposal becomes `failed`).
- 404 unknown id. 409 not pending (already decided or expired).
- 502/503 gateway unreachable or not configured.

Proposal:

```json
{
  "id": "a1b2c3d4e5f6",
  "tag": "Flare.Valve",
  "value": 0,
  "reason": "...",
  "observed": 0.5,
  "status": "pending|approved|rejected|expired|executed|failed",
  "created_by": "user:alice@x",
  "created_at": 1765800000.0,
  "expires_at": 1765800900.0,
  "decided_by": null,
  "decided_at": null,
  "result": null
}
```

Rules that must not change:

1. The service never uses a privileged token for interactive requests.
2. Approval executes with the approver's token; the gateway policy decides.
3. `execution_enabled` defaults to `false` (read-only phases).
4. Proposals expire (default 900 s) and can be claimed exactly once.

---

## 4. Peer-side tasks (C++), with exact scope

### D1. Datastore: batch access check (needed for permission-aware RAG)

`POST /api/v1/search/access`, body `{"file_ids":[int,...]}` (max 200), returns
`{"allowed":[int,...]}`: the subset the caller may read, using the same
permission logic as search and `GET /api/v1/search/document`. Unknown or
unreadable ids are simply omitted (never an error, never leak existence).

Correction to an earlier suggestion: do **not** check access by running a search
with a `file_id` filter. Full-text search only returns a file when the query
terms match its text, so it would wrongly deny readable files.

Tests: user A (reader) and user B (no grant) over the same ids; deny grants
override allows; ids from another organisation are omitted; encrypted files the
caller cannot decrypt are omitted. Until D1 exists, the skeleton falls back to
probing `GET /api/v1/search/document` per file.

### D2. Datastore: introspection

`GET /api/v1/auth/introspect` (Bearer) returns:

```json
{
  "id": 7,
  "email": "a@b",
  "organisation": "o",
  "domain": "d",
  "admin_level": 2,
  "is_platform_admin": false,
  "actor_type": "user",
  "expires_at": "2026-12-16T10:00:00Z"
}
```

Reuse the existing session claims types. No secrets. 401 for invalid or expired.

### G1. Gateway: identity in the policy context

Read first: `common/SecurityPort.hpp`, `gateway/security/PolicyEngine.*`,
`SecurityManager.cpp`, and `isAuthorizedField(...)` used by the HTTP handlers
(for example in `adapters/http/tags-handlers.cpp`).

- Add an identity-provider interface with `local` (default, current behavior) and
  `datastore` implementations (introspect plus TTL cache, short negative cache).
- Feed the resolved identity into the runtime context passed to
  `isAuthorizedField`, then expose `user.id`, `user.organisation`, `user.domain`,
  `user.admin_level`, `user.actor_type` to AngelScript policy rules.
- HTTP and WebSocket only in this task. The OPC UA and EtherNet/IP placeholders
  for client identity are a separate follow-up.

### G2. Gateway: decide the production write path

The prompt service's approval step calls `POST /tags/<name>` with a JSON value.
That endpoint only works when the runtime hooks tag access (the s7shell runtime);
on the plain gateway it answers 404 "Tag access not available". Decide one:
(a) run the approval path against the s7shell-hosted gateway, or (b) add a typed
write endpoint on the plain gateway (tag path in, value in, policy-checked,
identity-logged). Whichever you choose, keep the same request shape so the
prompt service needs only a config change.

---

## 5. Configuration reference (`SGRN_PROMPT_*`)

| Key                            | Default                  | Meaning                                      |
| ------------------------------ | ------------------------ | -------------------------------------------- |
| `HOST`, `PORT`                 | `127.0.0.1`, `8099`      | bind address                                 |
| `DATASTORE_URL`, `GATEWAY_URL` | unset                    | peers; either may be absent                  |
| `IDENTITY_PROVIDER`            | `datastore`              | `static` is for tests and offline dev only   |
| `INTROSPECT_TTL_S`             | `30`                     | identity cache lifetime                      |
| `LLM_PROVIDER`                 | `ollama`                 | or `openai` (any OpenAI-compatible endpoint) |
| `LLM_MODEL`                    | `qwen3:8b`               |                                              |
| `LLM_BASE_URL`, `LLM_API_KEY`  | unset                    | required for `openai`                        |
| `NUM_CTX`                      | `8192`                   | context for local models                     |
| `MAX_AGENT_STEPS`              | `8`                      | tool-loop bound                              |
| `MAX_TOOL_CHARS`               | `2500`                   | tool output cap (small local models)         |
| `EMBED_MODEL`                  | `bge-m3`                 |                                              |
| `VSTORE_PATH`                  | `sgrn_vectors.json`      | persisted vector store                       |
| `PROPOSALS_DB`                 | `sgrn_proposals.sqlite3` |                                              |
| `PROPOSAL_TTL_S`               | `900`                    | proposal lifetime                            |
| `REQUIRE_DISTINCT_APPROVER`    | `false`                  | approver must differ from proposer           |
| `EXECUTION_ENABLED`            | `false`                  | kill switch for approvals                    |

Hosted-provider example (Groq, any OpenAI-compatible endpoint works the same way):

```bash
export SGRN_PROMPT_LLM_PROVIDER=openai
export SGRN_PROMPT_LLM_BASE_URL=https://api.groq.com/openai/v1
export SGRN_PROMPT_LLM_MODEL=<model id>
export SGRN_PROMPT_LLM_API_KEY=...
```

---

## 6. Dashboard contract (React, datastore dashboard)

Create:

- `datastore/src/pages/prompt/page.tsx`: lazy-loaded in `App.tsx`, wrapped in
  `ProtectedRoute`, matching the existing page structure.
- `datastore/src/pages/prompt/` components: chat view, tool-call trace panel,
  proposal queue (approve and reject buttons, expiry countdown, observed value
  next to proposed value).
- `types/src/prompt.ts`: the shared types below.
- A feature flag: the route and sidebar entry appear only when
  `GET <prompt-base>/v1/health` succeeds.

Use concrete state types for the page (one reducer or store with typed state)
instead of many separate `useState` hooks.

`types/src/prompt.ts` and the client functions (paste-ready):

```ts
export type ChatRole = "user" | "assistant";
export interface ChatMessage {
  role: ChatRole;
  content: string;
}

export type ChatEvent =
  | {
      type: "tool_call";
      id: string;
      name: string;
      args: Record<string, unknown>;
    }
  | { type: "tool_result"; id: string; name: string; content: string }
  | { type: "message"; content: string }
  | { type: "error"; message: string }
  | { type: "done" };

export type ProposalStatus =
  "pending" | "approved" | "rejected" | "expired" | "executed" | "failed";

export interface Proposal {
  id: string;
  tag: string;
  value: unknown;
  reason: string;
  observed: unknown;
  status: ProposalStatus;
  created_by: string;
  created_at: number;
  expires_at: number;
  decided_by: string | null;
  decided_at: number | null;
  result: unknown;
}

/** Reads the SSE stream with fetch (EventSource cannot send an Authorization header). */
export async function streamChat(
  baseUrl: string,
  token: string,
  messages: ChatMessage[],
  onEvent: (ev: ChatEvent) => void,
  signal?: AbortSignal,
): Promise<void> {
  const res = await fetch(`${baseUrl}/v1/chat`, {
    method: "POST",
    headers: {
      Authorization: `Bearer ${token}`,
      "Content-Type": "application/json",
    },
    body: JSON.stringify({ messages }),
    signal,
  });
  if (!res.ok || !res.body) throw new Error(`chat failed: HTTP ${res.status}`);
  const reader = res.body.getReader();
  const decoder = new TextDecoder();
  let buffer = "";
  for (;;) {
    const { value, done } = await reader.read();
    if (done) break;
    buffer += decoder.decode(value, { stream: true });
    let end: number;
    while ((end = buffer.indexOf("\n\n")) >= 0) {
      const frame = buffer.slice(0, end);
      buffer = buffer.slice(end + 2);
      for (const line of frame.split("\n")) {
        if (line.startsWith("data: "))
          onEvent(JSON.parse(line.slice(6)) as ChatEvent);
      }
    }
  }
}

async function call<T>(
  baseUrl: string,
  token: string,
  path: string,
  method = "GET",
): Promise<T> {
  const res = await fetch(`${baseUrl}${path}`, {
    method,
    headers: { Authorization: `Bearer ${token}` },
  });
  if (!res.ok) {
    let detail = "";
    try {
      detail = JSON.stringify((await res.json()).detail ?? "");
    } catch {
      /* not json */
    }
    throw new Error(`HTTP ${res.status} ${detail}`.trim());
  }
  return (await res.json()) as T;
}

export const listProposals = (b: string, t: string, status?: ProposalStatus) =>
  call<{ proposals: Proposal[] }>(
    b,
    t,
    `/v1/proposals${status ? `?status=${status}` : ""}`,
  );
export const approveProposal = (b: string, t: string, id: string) =>
  call<Proposal>(b, t, `/v1/proposals/${id}/approve`, "POST");
export const rejectProposal = (b: string, t: string, id: string) =>
  call<Proposal>(b, t, `/v1/proposals/${id}/reject`, "POST");
```

UI rules: show every `tool_call` and `tool_result` in a collapsible trace; show
`error` events inline; disable Approve when the proposal is not `pending`; show a
clear message on 403 ("you are not allowed to write this tag"); never display
tokens.

Gateway Svelte dashboard: show the resolved identity and add an "Open in
workspace" link only. No rewrite, no framework merge.

---

## 7. Order of work and acceptance

1. Install the product with `pip install -e 'sgrn/python/prompt[dev]'` and
   `pytest` (24 tests must pass).
2. D2 (introspect), then switch `IDENTITY_PROVIDER=datastore` and sign in with a
   real account. Acceptance: `/v1/proposals` returns 200 for a real token and
   401 for a bad one.
3. G2 decision, then a manual end-to-end check: read a tag through the agent on
   the simulator.
4. D1 (batch access). Acceptance: with two users, the one without a grant never
   receives that domain's chunks (extend `tests/test_agent_knowledge.py` with a
   live-datastore variant).
5. G1 (gateway identity). Acceptance: the same token that signs in to the
   datastore reads allowed gateway paths and is denied others.
6. Dashboard page (Section 6). Acceptance: chat, trace, approve and reject work
   against the simulator; a user without write permission sees the denial.
7. Run the evaluation harness (plan Phase 7) against `/v1/chat`.

## 8. Verify before trusting (I could not check these)

- How the dashboard stores the session token (memory, local storage, or an
  httpOnly cookie). If it is a cookie, the reverse proxy must inject the Bearer
  header, or the prompt service must accept the cookie; the page examples above
  assume the token is available to JavaScript.
- Whether the reverse proxy buffers SSE. Disable buffering for `/prompt-api/`
  (the service already sends `X-Accel-Buffering: no`).
- The real `search`, `document` and `introspect` JSON shapes against the skeleton's
  assumptions (`hits[].file_id`, `content_text`, flat or `{"user": ...}` claims).
- That your chosen local model's output has no leaked reasoning text in
  `message` events; adjust the model options if it does.
- Latency of the tool loop on your CPU-only machine with `qwen3:8b` versus a
  smaller model or a hosted free tier.
- Security hygiene: never log `Authorization` headers; keep CORS closed (same
  origin through the proxy); keep `EXECUTION_ENABLED=false` until the plan's
  Phase 9 prerequisites are met.
