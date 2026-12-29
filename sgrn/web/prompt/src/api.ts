import type { ChatEvent, ChatMessage, Health, Proposal } from "./types";

const configuredBase = import.meta.env.VITE_PROMPT_BASE_URL as
  string | undefined;
const baseUrl = (
  configuredBase ?? (import.meta.env.DEV ? "" : "/sgrn/prompt-api")
).replace(/\/$/, "");

export async function signIn(
  email: string,
  password: string,
): Promise<{
  token: string;
  user?: { first_name?: string; family_name?: string; email?: string };
}> {
  const response = await fetch("/api/v1/auth/user/signin", {
    method: "POST",
    headers: { Accept: "application/json", "Content-Type": "application/json" },
    body: JSON.stringify({ email, password }),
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
  path: string,
  token: string,
  init?: RequestInit,
): Promise<T> {
  const response = await fetch(`${baseUrl}${path}`, {
    ...init,
    headers: { ...headers(token), ...init?.headers },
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
  token: string,
): Promise<{ proposals: Proposal[] }> {
  return request<{ proposals: Proposal[] }>(
    "/v1/proposals?status=pending",
    token,
  );
}

export function decideProposal(
  token: string,
  id: string,
  decision: "approve" | "reject",
): Promise<Proposal> {
  return request<Proposal>(
    `/v1/proposals/${encodeURIComponent(id)}/${decision}`,
    token,
    { method: "POST" },
  );
}

export async function streamChat(
  token: string,
  messages: ChatMessage[],
  onEvent: (event: ChatEvent) => void,
  signal: AbortSignal,
): Promise<void> {
  const response = await fetch(`${baseUrl}/v1/chat`, {
    method: "POST",
    signal,
    headers: { ...headers(token), "Content-Type": "application/json" },
    body: JSON.stringify({ messages }),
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
      const data = frame.split("\n").find((line) => line.startsWith("data: "));
      if (data) onEvent(JSON.parse(data.slice(6)) as ChatEvent);
      boundary = buffer.indexOf("\n\n");
    }
    if (chunk.done) break;
  }
}
