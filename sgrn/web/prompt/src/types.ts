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

export interface Health {
  status: string;
  datastore: boolean;
  gateway: boolean;
  knowledge_base: boolean;
  execution_enabled: boolean;
}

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
  decided_by?: string | null;
  result?: unknown;
}
