// @/pages/profile/page.tsx
//
// Architecture overview:
//   Custom Hooks (logic)
//     useStorageStats   – fetches & holds storage telemetry
//     useProfileForm    – profile field state + submit handler
//     usePasswordForm   – password field state + submit handler
//
//   Local Components (UI)
//     UserInfoCard      – avatar, name, role badge, email, org
//     StorageStatRow    – labelled progress-bar row (reusable inside stats)
//     StorageStatsCard  – storage telemetry panel
//     ProfileForm       – profile fields form card
//     PasswordForm      – password change form card
//     SecurityAlert     – bottom protocol-alert banner

import { useState, useEffect } from "react";
import { motion } from "framer-motion";
import { useNavigate } from "react-router-dom";
import { Lock, Loader2, User, Mail, Shield, Building2, Phone, HardDrive, Zap } from "lucide-react";

import { PageLayout } from "@/components/PageLayout";
import { HelpLink } from "@/components/HelpLink";
import { useAuth } from "@/contexts/AuthContext";
import { useEvent } from "@/contexts/EventContext";
import { authenticatedFetch, jsonBody, processResponse } from "@/backend/api/fetcher";
import type { UpdatePasswordRequest, UpdateUserInfoRequest } from "@sgrn/datastore/requests";
import { SessionBackendApiEndpoints, QueryListBackendApiEndpoints, StorageBackendApiEndpoints } from "@/backend/endpoints";
import { handleSgrnResult } from "@/backend/errorHandler";

// ─── types ───────────────────────────────────────────────────────────────────

interface StorageStats {
    file_count: number;
    total_original_bytes: number;
    total_compressed_bytes: number;
    storage_limit: number | null;
}

// ─── helpers ─────────────────────────────────────────────────────────────────

function formatBytes(t_bytes: number): string {
    if (t_bytes === 0) return "0 Bytes";
    const k = 1024;
    const sizes = ["Bytes", "KB", "MB", "GB", "TB"];
    const i = Math.floor(Math.log(t_bytes) / Math.log(k));
    return `${parseFloat((t_bytes / Math.pow(k, i)).toFixed(2))} ${sizes[i]}`;
}

// ─── custom hooks ────────────────────────────────────────────────────────────

/** Fetches storage telemetry for the current user. */
function useStorageStats(t_user_id: number | string | undefined) {
    const [stats, setStats] = useState<StorageStats | null>(null);
    const [loading, setLoading] = useState(true);

    useEffect(() => {
        if (!t_user_id) return;

        let cancelled = false;
        (async () => {
            try {
                const res = await authenticatedFetch(StorageBackendApiEndpoints.GET_STATS);
                const result = await processResponse<StorageStats>(res);
                if (!cancelled && handleSgrnResult(result)) setStats(result.data);
            } catch (err) {
                console.error("Failed to fetch storage stats", err);
            } finally {
                if (!cancelled) setLoading(false);
            }
        })();

        return () => {
            cancelled = true;
        };
    }, [t_user_id]);

    return { stats, loading };
}

/** Manages the profile info form state and submission. */
function useProfileForm(
    t_user: ReturnType<typeof useAuth>["user"],
    t_login: ReturnType<typeof useAuth>["login"],
    t_show_event: ReturnType<typeof useEvent>["showEvent"],
) {
    const [loading, setLoading] = useState(false);
    const [fields, setFields] = useState({
        first_name: t_user?.first_name ?? "",
        family_name: t_user?.family_name ?? "",
        phone_number: t_user?.phone_number ?? "",
    });

    const handleChange = (t_e: React.ChangeEvent<HTMLInputElement>) =>
        setFields((t_prev) => ({ ...t_prev, [t_e.target.name]: t_e.target.value }));

    const handleSubmit = async (t_e: React.FormEvent) => {
        t_e.preventDefault();
        setLoading(true);
        try {
            const res = await authenticatedFetch(QueryListBackendApiEndpoints.UPDATE_USER_INFO, {
                method: "POST",
                ...jsonBody<UpdateUserInfoRequest>(fields),
            });
            const result = await processResponse<{ message: string }>(res);
            if (handleSgrnResult(result)) {
                t_show_event("success", "Profile updated successfully!");
                if (t_user) {
                    const token = sessionStorage.getItem("SGRN-TOKEN") || localStorage.getItem("SGRN-TOKEN") || "";
                    t_login({ ...t_user, ...fields }, token);
                }
            }
        } catch {
            t_show_event("error", "Failed to update profile info.");
        } finally {
            setLoading(false);
        }
    };

    return { fields, loading, handleChange, handleSubmit };
}

/** Manages the password change form state and submission. */
function usePasswordForm(
    t_logout: ReturnType<typeof useAuth>["logout"],
    t_show_event: ReturnType<typeof useEvent>["showEvent"],
    t_navigate: ReturnType<typeof useNavigate>,
) {
    const [loading, setLoading] = useState(false);
    const [fields, setFields] = useState({
        old_password: "",
        new_password: "",
        confirm_password: "",
    });

    const handleChange = (t_e: React.ChangeEvent<HTMLInputElement>) =>
        setFields((t_prev) => ({ ...t_prev, [t_e.target.name]: t_e.target.value }));

    const handleSubmit = async (t_e: React.FormEvent) => {
        t_e.preventDefault();

        if (fields.new_password !== fields.confirm_password) return t_show_event("error", "New passwords do not match");
        if (fields.new_password.length < 8) return t_show_event("warning", "Password must be at least 8 characters long");

        setLoading(true);
        try {
            const res = await authenticatedFetch(SessionBackendApiEndpoints.UPDATE_PASSWORD, {
                method: "POST",
                ...jsonBody<UpdatePasswordRequest>({
                    old_password: fields.old_password,
                    new_password: fields.new_password,
                }),
            });
            const result = await processResponse<{ message: string }>(res);
            if (handleSgrnResult(result)) {
                t_show_event("success", result.data.message || "Password updated successfully!");
                setTimeout(() => {
                    t_logout();
                    t_navigate("/signin");
                }, 2000);
            }
        } catch {
            t_show_event("error", "Failed to update password. Please try again.");
        } finally {
            setLoading(false);
        }
    };

    return { fields, loading, handleChange, handleSubmit };
}

// ─── local components ────────────────────────────────────────────────────────

interface UserInfoCardProps {
    user: NonNullable<ReturnType<typeof useAuth>["user"]>;
    isAdmin: boolean;
}

function UserInfoCard({ user: t_user, isAdmin: t_is_admin }: UserInfoCardProps) {
    const org_name = typeof t_user.organisation === "string" ? t_user.organisation : (t_user.organisation?.name ?? "N/A");

    return (
        <div className="profile-card profile-card-widget">
            <div className="profile-avatar">
                <User size={48} />
            </div>
            <h2 className="profile-name">
                {t_user.first_name} {t_user.family_name}
            </h2>
            <div className={`profile-role-badge ${t_is_admin ? "profile-role-badge--admin" : ""}`}>
                {t_is_admin && <Shield size={12} />}
                <span>{t_is_admin ? "Administrator" : "Standard User"}</span>
            </div>

            <div className="profile-details">
                <div className="profile-detail-group">
                    <label className="profile-detail-label">Email Address</label>
                    <div className="profile-detail-value">
                        <Mail size={12} className="profile-detail-icon" />
                        {t_user.email}
                    </div>
                </div>
                <div className="profile-detail-group">
                    <label className="profile-detail-label">Organisation</label>
                    <div className="profile-detail-value">
                        <Building2 size={12} className="profile-detail-icon" />
                        {org_name}
                    </div>
                </div>
            </div>
        </div>
    );
}

interface StorageStatRowProps {
    label: string;
    value: string;
    usedBytes: number;
    limitBytes: number | null | undefined;
    subLeft: string;
    subRight: string;
    warning?: boolean;
}

function StorageStatRow({
    label: t_label,
    value: t_value,
    usedBytes: t_used_bytes,
    limitBytes: t_limit_bytes,
    subLeft: t_sub_left,
    subRight: t_sub_right,
    warning: t_warning,
}: StorageStatRowProps) {
    const pct = t_limit_bytes ? Math.min(100, (t_used_bytes / t_limit_bytes) * 100) : 0;

    return (
        <div className="stats-row">
            <div className="stats-row-top">
                <span className="stats-label">{t_label}</span>
                <span className="stats-value">{t_value}</span>
            </div>
            <div className="storage-progress-container">
                <div
                    className={`storage-progress-bar ${t_warning ? "storage-progress-bar-warning" : ""}`}
                    style={{ "--progress": `${pct}%` } as React.CSSProperties}
                />
            </div>
            <div className="stats-sub">
                <span>{t_sub_left}</span>
                <span>{t_sub_right}</span>
            </div>
        </div>
    );
}

interface StorageStatsCardProps {
    stats: StorageStats | null;
    loading: boolean;
    user: NonNullable<ReturnType<typeof useAuth>["user"]>;
}

function StorageStatsCard({ stats: t_stats, loading: t_loading, user: t_user }: StorageStatsCardProps) {
    const compression_savings =
        t_stats && t_stats.total_original_bytes > 0
            ? Math.round((1 - t_stats.total_compressed_bytes / t_stats.total_original_bytes) * 100)
            : 0;

    const storage_warning = !!t_stats?.storage_limit && t_stats.total_compressed_bytes / t_stats.storage_limit > 0.9;

    return (
        <div className="stats-card profile-stats-widget">
            <div className="stats-header">
                <HardDrive size={16} className="text-primary" />
                <span className="stats-title">Storage Status</span>
            </div>
            <div className="stats-body">
                {t_loading ? (
                    <div className="admin-center-pad">
                        <Loader2 size={24} className="drive-spin text-muted-foreground" />
                    </div>
                ) : t_stats ? (
                    <>
                        <StorageStatRow
                            label="Data Volume"
                            value={formatBytes(t_stats.total_compressed_bytes)}
                            usedBytes={t_stats.total_compressed_bytes}
                            limitBytes={t_stats.storage_limit}
                            subLeft={`RAW: ${formatBytes(t_stats.total_original_bytes)}`}
                            subRight={`QUOTA: ${t_stats.storage_limit ? formatBytes(t_stats.storage_limit) : "INF"}`}
                            warning={storage_warning}
                        />

                        {compression_savings > 0 && (
                            <div className="stats-banner">
                                <Zap size={14} className="text-primary" />
                                <span className="stats-banner-text">-{compression_savings}% STORAGE REDUCTION (ZSTD)</span>
                            </div>
                        )}

                        <div className="stats-divider">
                            <StorageStatRow
                                label="Object Registry"
                                value={String(t_user.total_entry_count ?? t_stats.file_count)}
                                usedBytes={t_user.total_entry_count ?? t_stats.file_count}
                                limitBytes={t_user.entry_count_limit}
                                subLeft={`REG: ${t_user.total_entry_count ?? t_stats.file_count}`}
                                subRight={`LIMIT: ${t_user.entry_count_limit ?? "INF"}`}
                            />
                        </div>
                    </>
                ) : (
                    <div className="profile-muted-italic">TELEMETRY UNAVAILABLE</div>
                )}
            </div>
        </div>
    );
}

interface ProfileFormProps {
    fields: ReturnType<typeof useProfileForm>["fields"];
    loading: boolean;
    onChange: (e: React.ChangeEvent<HTMLInputElement>) => void;
    onSubmit: (e: React.FormEvent) => void;
}

function ProfileForm({ fields: t_fields, loading: t_loading, onChange: t_on_change, onSubmit: t_on_submit }: ProfileFormProps) {
    return (
        <div className="reg-card profile-config-widget">
            <div className="reg-header">
                <User size={18} className="text-primary" />
                <h3 className="reg-title">Profile Configuration</h3>
            </div>
            <form onSubmit={t_on_submit} className="reg-form">
                <div className="reg-input-group">
                    <div className="credential-field">
                        <label>First Name</label>
                        <input
                            name="first_name"
                            value={t_fields.first_name}
                            onChange={t_on_change}
                            className="input-desktop"
                            placeholder="GIVEN NAME"
                            disabled={t_loading}
                            required
                        />
                    </div>
                    <div className="credential-field">
                        <label>Family Name</label>
                        <input
                            name="family_name"
                            value={t_fields.family_name}
                            onChange={t_on_change}
                            className="input-desktop"
                            placeholder="SURNAME"
                            disabled={t_loading}
                            required
                        />
                    </div>
                </div>

                <div className="credential-field credential-field--narrow">
                    <label>Terminal Number</label>
                    <div className="credential-input-wrap">
                        <Phone size={14} className="credential-input-icon" />
                        <input
                            name="phone_number"
                            className="input-desktop credential-input-padded"
                            value={t_fields.phone_number}
                            onChange={t_on_change}
                            placeholder="+CC 000 000 000"
                            disabled={t_loading}
                        />
                    </div>
                </div>

                <div className="admin-actions-right admin-mt-1">
                    <button type="submit" className="btn-desktop-primary btn-desktop--wide" disabled={t_loading}>
                        {t_loading ? "PROCESSING..." : "COMMIT CHANGES"}
                    </button>
                </div>
            </form>
        </div>
    );
}

interface PasswordFormProps {
    fields: ReturnType<typeof usePasswordForm>["fields"];
    loading: boolean;
    onChange: (e: React.ChangeEvent<HTMLInputElement>) => void;
    onSubmit: (e: React.FormEvent) => void;
}

function PasswordForm({ fields: t_fields, loading: t_loading, onChange: t_on_change, onSubmit: t_on_submit }: PasswordFormProps) {
    return (
        <div className="reg-card profile-security-widget">
            <div className="reg-header flex items-center justify-between gap-2">
                <div className="flex items-center gap-2">
                    <Lock size={18} className="text-primary" />
                    <h3 className="reg-title">Security Credentials</h3>
                </div>
                <HelpLink topic="userProfile" label="Account guide" compact={false} />
            </div>
            <form onSubmit={t_on_submit} className="reg-form">
                <div className="credential-field credential-field--narrow">
                    <label>Current Password</label>
                    <input
                        name="old_password"
                        type="password"
                        autoComplete="current-password"
                        value={t_fields.old_password}
                        onChange={t_on_change}
                        className="input-desktop"
                        placeholder="••••••••"
                        disabled={t_loading}
                        required
                    />
                </div>

                <div className="reg-input-group">
                    <div className="credential-field">
                        <label>New Access Key</label>
                        <input
                            name="new_password"
                            type="password"
                            autoComplete="new-password"
                            value={t_fields.new_password}
                            onChange={t_on_change}
                            className="input-desktop"
                            placeholder="••••••••"
                            disabled={t_loading}
                            required
                        />
                    </div>
                    <div className="credential-field">
                        <label>Confirm Access Key</label>
                        <input
                            name="confirm_password"
                            type="password"
                            autoComplete="new-password"
                            value={t_fields.confirm_password}
                            onChange={t_on_change}
                            className="input-desktop"
                            placeholder="••••••••"
                            disabled={t_loading}
                            required
                        />
                    </div>
                </div>

                <div className="admin-actions-right admin-mt-1">
                    <button type="submit" className="btn-desktop-secondary btn-desktop--wide" disabled={t_loading}>
                        {t_loading ? "UPDATING..." : "ROTATE PASSWORD"}
                    </button>
                </div>
            </form>
        </div>
    );
}

function SecurityAlert() {
    return (
        <div className="security-alert profile-alert-widget">
            <Shield size={18} className="text-primary shrink-0" />
            <p>
                <strong>PROTOCOL ALERT:</strong> Modifying your access credentials will terminate all active session tokens across the
                industrial network. Re-authentication will be mandatory on all terminals.
            </p>
        </div>
    );
}

// ─── page ────────────────────────────────────────────────────────────────────

export default function ProfilePage() {
    const { user, login, logout } = useAuth();
    const { showEvent: show_event } = useEvent();
    const navigate = useNavigate();

    const is_admin = typeof user?.role === "string" ? user.role === "admin" : user?.role?.name === "admin";

    const { stats, loading: stats_loading } = useStorageStats(user?.id);
    const profile = useProfileForm(user, login, show_event);
    const password = usePasswordForm(logout, show_event, navigate);

    if (!user) return null;

    return (
        <PageLayout>
            <motion.div
                initial={{ opacity: 0, y: 10 }}
                animate={{ opacity: 1, y: 0 }}
                transition={{ duration: 0.3 }}
                className="profile-layout"
            >
                <UserInfoCard user={user} isAdmin={is_admin} />
                <StorageStatsCard stats={stats} loading={stats_loading} user={user} />
                <ProfileForm
                    fields={profile.fields}
                    loading={profile.loading}
                    onChange={profile.handleChange}
                    onSubmit={profile.handleSubmit}
                />
                <PasswordForm
                    fields={password.fields}
                    loading={password.loading}
                    onChange={password.handleChange}
                    onSubmit={password.handleSubmit}
                />
                <SecurityAlert />
            </motion.div>
        </PageLayout>
    );
}
