// src/types/index.ts

// -----------------------------------------------------------------------
// User and Authentication Types
// -----------------------------------------------------------------------
export const UserStatus = {
    ACTIVE: "active",
    SUSPENDED: "suspended",
    INVITED: "invited",
} as const;

export type UserStatus = (typeof UserStatus)[keyof typeof UserStatus];

export interface User {
    id: number;
    first_name: string;
    family_name: string;
    email: string;
    status?: UserStatus | string;
    domain?: string;
    phone_number?: string | null;
    organisation?: string;

    // Session admin level resolved by the backend from core.admin_level
    // (0 = none, 1 = domain, 2 = organisation, 3 = platform).
    role?: string | { name: string; code?: number };
    admin_level?: number;
    admin_level_name?: string;
    is_platform_admin?: boolean;
    can_index?: boolean;
    can_read_personal?: boolean;
    can_write_personal?: boolean;

    total_virtual_size?: number;
    total_real_size?: number;
    storage_limit?: number | null;
    total_entry_count?: number;
    entry_count_limit?: number | null;
}

// -----------------------------------------------------------------------
// File Upload Types
// -----------------------------------------------------------------------
export type UploadMode = "single" | "batch" | "archive";

export type UploadStatus = "idle" | "uploading" | "success" | "error" | "chunk_required";

export interface UploadConstraints {
    chunking_file_threshold: number; // in bytes
    max_file_size: number; // in bytes
    allowed_extensions?: string[];
    max_batch_size?: number;
}

// -----------------------------------------------------------------------
// Window Management Types
// -----------------------------------------------------------------------
export interface WindowProps {
    id: string;
    title: string;
    icon: React.ComponentType<{ size?: number; className?: string }>;
    is_open: boolean;
    is_minimized: boolean;
    component: React.ReactNode;
}

// -----------------------------------------------------------------------
// API Response Types
// -----------------------------------------------------------------------
export interface ApiResponse<T = unknown> {
    success?: boolean;
    result?: string;
    data?: T;
    error?: string;
}

export interface UploadResponse {
    result: string;
    uploaded_files?: string[];
    failed_files?: Array<{
        filename: string;
        error: string;
    }>;
}
