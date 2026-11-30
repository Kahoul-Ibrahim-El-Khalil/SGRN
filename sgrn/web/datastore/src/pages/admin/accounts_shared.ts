// ============================================================================
// SHARED
// ============================================================================

export interface DomainRecord {
    id: number;
    name: string;
    parent_id?: number | null;
    path?: string | null;
    encryption_policy?: "none" | "optional" | "required" | string;
}

export const ENCRYPTION_POLICIES = ["none", "optional", "required"] as const;
export type EncryptionPolicy = (typeof ENCRYPTION_POLICIES)[number];

export const ENCRYPTION_POLICY_LABELS: Record<EncryptionPolicy, string> = {
    none: "none (Plaintext only)",
    optional: "optional (Client selects)",
    required: "required (Enforce AES-256-GCM)",
};

export const statusBadgeLabel = (t_status: string | null | undefined): string => (t_status || "unknown").toUpperCase();
