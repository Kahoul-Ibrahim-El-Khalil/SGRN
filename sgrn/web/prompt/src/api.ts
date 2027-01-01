import type { ChatEvent, ChatMessage, Health, Proposal } from "./types";

const configured_base = import.meta.env.VITE_PROMPT_BASE_URL as
  string | undefined;
const base_url = (
  configured_base ?? (import.meta.env.DEV ? "" : "/sgrn/prompt-api")
).replace(/\/$/, "");

export async function signIn(
  t_email: string,
  t_password: string,
): Promise<{
  token: string;
  user?: { first_name?: string; family_name?: string; email?: string };
}> {
  const response = await fetch("/api/v1/auth/user/signin", {
    method: "POST",
    headers: { Accept: "application/json", "Content-Type": "application/json" },
    body: JSON.stringify({ email: t_email, password: t_password }),
  });
  const payload = (await response.json().catch(() => ({}))) as {
    data?: {
      token: string;
      user?: { first_name?: string; family_name?: string; email?: string };
    };
    token?: string;
    user?: { first_name?: string; family_name?: string; email?: string };
    message?: string;
  };
  if (!response.ok)
    throw new Error(
      payload.message ?? `Sign in failed: HTTP ${response.status}`,
    );
  const result = payload.data ?? payload;
  if (!result.token)
    throw new Error("Sign in response did not contain a session token");
  return result as {
    token: string;
    user?: { first_name?: string; family_name?: string; email?: string };
  };
}

function headers(token: string): HeadersInit {
  return { Accept: "application/json", Authorization: `Bearer ${token}` };
}

async function request<T>(
  t_path: string,
  token: string,
  t_init?: RequestInit,
): Promise<T> {
  const response = await fetch(`${base_url}${t_path}`, {
    ...t_init,
    headers: { ...headers(token), ...t_init?.headers },
  });
  if (!response.ok) {
    throw new Error(`Request failed: HTTP ${response.status}`);
  }
  return (await response.json()) as T;
}

export function getHealth(): Promise<Health> {
  return request<Health>("/v1/health", "");
}

export function loadLlm(
  token: string,
): Promise<{ loaded: boolean; model: string }> {
  return request<{ loaded: boolean; model: string }>("/v1/llm/load", token, {
    method: "POST",
  });
}

export function listProposals(
  t_token: string,
): Promise<{ proposals: Proposal[] }> {
  return request<{ proposals: Proposal[] }>(
    "/v1/proposals?status=pending",
    t_token,
  );
}

export function decideProposal(
  t_token: string,
  t_id: string,
  t_decision: "approve" | "reject",
): Promise<Proposal> {
  return request<Proposal>(
    `/v1/proposals/${encodeURIComponent(t_id)}/${t_decision}`,
    t_token,
    { method: "POST" },
  );
}

export async function streamChat(
  token: string,
  t_messages: ChatMessage[],
  t_on_event: (event: ChatEvent) => void,
  t_signal: AbortSignal,
): Promise<void> {
  const response = await fetch(`${base_url}/v1/chat`, {
    method: "POST",
    signal: t_signal,
    headers: { ...headers(token), "Content-Type": "application/json" },
    body: JSON.stringify({ messages: t_messages }),
  });
  if (!response.ok || !response.body) {
    throw new Error(`Chat failed: HTTP ${response.status}`);
  }

  const reader = response.body.getReader();
  const decoder = new TextDecoder();
  let buffer = "";
  while (true) {
    const chunk = await reader.read();
    buffer += decoder.decode(chunk.value, { stream: !chunk.done });
    let boundary = buffer.indexOf("\n\n");
    while (boundary >= 0) {
      const frame = buffer.slice(0, boundary);
      buffer = buffer.slice(boundary + 2);
      const data = frame
        .split("\n")
        .find((t_line) => t_line.startsWith("data: "));
      if (data) t_on_event(JSON.parse(data.slice(6)) as ChatEvent);
      boundary = buffer.indexOf("\n\n");
    }
    if (chunk.done) break;
  }
}
