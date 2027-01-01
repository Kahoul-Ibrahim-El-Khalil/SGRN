// @/pages/drive/components/VersionHistory.tsx
//
// Version history for a single file, shown as a dropdown under a toggle
// button (it lives inside the details dialog, but is not part of its body).
//
// Layout of this file:
//   VersionHistory        – toggle button + collapsible region (public entry)
//   VersionHistoryPanel   – owns the data hook; only mounted while open, so
//                           the versions request is made on demand
//   VersionList / VersionRow / VersionBadge – presentation
//   StorageSavings        – "x stored for y of history" summary
//   RetentionControl      – "keep newest N" + prune button

import { useId, useState, type ChangeEvent, type ReactNode } from "react";
import { ChevronDown, Download, History, Layers, RotateCcw, Trash2 } from "lucide-react";
import type { DriveFile } from "@sgrn/types";
import type { StorageScope } from "@/pages/drive/api";
import type { FileVersion } from "@/pages/drive/versioning";
import { formatDate, formatFileSize } from "@/pages/drive/format";
import { normalizeKeepCount, useFileVersionHistory } from "@/pages/drive/hooks/useFileVersionHistory";
import { HelpLink } from "@/components/HelpLink";

interface VersionHistoryProps {
    file: DriveFile;
    scope?: StorageScope;
    onChanged?: () => void;
    canWrite?: boolean;
    canDelete?: boolean;
}

// ─── helpers ─────────────────────────────────────────────────────────────────

/** Badge text for how a non-current version is stored, or null for the current one. */
function storageKindLabel(t_version: FileVersion): string | null {
    if (t_version.is_current) return null;
    if (t_version.storage_kind === "delta") return "DELTA";
    return t_version.is_checkpoint ? "CHECKPOINT" : "FULL";
}

/** "Nov 19, 2026 · 1.4 KB · stored as 200 B delta · encrypted" */
function describeVersion(t_version: FileVersion): string {
    const parts = [formatDate(t_version.created_at), formatFileSize(t_version.original_size)];
    if (t_version.storage_kind === "delta") parts.push(`stored as ${formatFileSize(t_version.stored_size)} delta`);
    if (t_version.is_encrypted) parts.push("encrypted");
    return parts.join(" · ");
}

function isValidKeepCount(t_text: string): boolean {
    const value = Number(t_text);
    return t_text.trim() !== "" && Number.isInteger(value) && value >= 1;
}

// ─── small presentational pieces ─────────────────────────────────────────────

function IconButton({
    title: t_title,
    disabled: t_disabled = false,
    onClick: t_on_click,
    children: t_children,
}: {
    title: string;
    disabled?: boolean;
    onClick: () => void;
    children: ReactNode;
}) {
    return (
        <button type="button" title={t_title} aria-label={t_title} disabled={t_disabled} onClick={t_on_click} className="version-icon-btn">
            {t_children}
        </button>
    );
}

function VersionBadge({ children: t_children, current: t_current = false }: { children: ReactNode; current?: boolean }) {
    return (
        <span
            className={`inline-flex items-center px-1.5 py-0.5 text-[10px] font-mono tracking-wide border ${t_current ? "version-badge--current" : "version-badge"}`}
        >
            {t_children}
        </span>
    );
}

interface VersionRowProps {
    version: FileVersion;
    busy: boolean;
    canWrite: boolean;
    onDownload: (version: FileVersion) => void;
    onRestore: (version: FileVersion) => void;
}

function VersionRow({
    version: t_version,
    busy: t_busy,
    canWrite: t_can_write,
    onDownload: t_on_download,
    onRestore: t_on_restore,
}: VersionRowProps) {
    const kind_label = storageKindLabel(t_version);

    return (
        <article className={`version-row${t_version.is_current ? " version-row--current" : ""}`}>
            <div className="flex items-center justify-between gap-2">
                <div className="flex items-center gap-1.5 flex-wrap">
                    <strong>v{t_version.version_no}</strong>
                    {t_version.is_current && <VersionBadge current>CURRENT</VersionBadge>}
                    {kind_label && <VersionBadge>{kind_label}</VersionBadge>}
                    {t_version.restored_from_version_id !== null && <VersionBadge>RESTORE</VersionBadge>}
                </div>
                <div className="flex items-center gap-1">
                    <IconButton
                        title={`Download version ${t_version.version_no}`}
                        disabled={t_busy}
                        onClick={() => t_on_download(t_version)}
                    >
                        <Download size={15} />
                    </IconButton>
                    {t_can_write && !t_version.is_current && (
                        <IconButton
                            title={`Restore version ${t_version.version_no}`}
                            disabled={t_busy}
                            onClick={() => t_on_restore(t_version)}
                        >
                            <RotateCcw size={15} />
                        </IconButton>
                    )}
                </div>
            </div>
            <div className="mt-1 text-xs text-muted-foreground">{describeVersion(t_version)}</div>
            {t_version.comment && <p className="mt-1 text-sm break-words">{t_version.comment}</p>}
        </article>
    );
}

function StorageSavings({ versions: t_versions }: { versions: FileVersion[] }) {
    if (t_versions.length < 2) return null;

    const stored_bytes = t_versions.reduce((t_total, t_version) => t_total + t_version.stored_size, 0);
    const logical_bytes = t_versions.reduce((t_total, t_version) => t_total + t_version.original_size, 0);
    const saved_percent = logical_bytes > stored_bytes ? Math.round((1 - stored_bytes / logical_bytes) * 100) : 0;

    return (
        <div className="flex items-start gap-2 text-xs text-muted-foreground mb-3">
            <Layers size={13} className="mt-0.5 shrink-0" />
            <span>
                {formatFileSize(stored_bytes)} stored for {formatFileSize(logical_bytes)} of history
                {saved_percent > 0 ? ` (${saved_percent}% saved by deltas)` : ""}
            </span>
        </div>
    );
}

interface RetentionControlProps {
    keepInput: number;
    busy: boolean;
    onKeepChange: (keep: number) => void;
    onPrune: () => void;
}

/**
 * Keeps the raw text locally so the field can be cleared and retyped; only a
 * valid whole number >= 1 is pushed to the hook, and the prune button is
 * disabled for anything else.
 */
function RetentionControl({
    keepInput: t_keep_input,
    busy: t_busy,
    onKeepChange: t_on_keep_change,
    onPrune: t_on_prune,
}: RetentionControlProps) {
    const input_id = useId();
    const [text, setText] = useState(String(t_keep_input));

    const handleChange = (t_event: ChangeEvent<HTMLInputElement>) => {
        const next = t_event.currentTarget.value;
        setText(next);
        if (isValidKeepCount(next)) t_on_keep_change(Number(next));
    };

    return (
        <div className="version-retention">
            <label htmlFor={input_id}>Keep newest</label>
            <input
                id={input_id}
                type="number"
                min={1}
                step={1}
                inputMode="numeric"
                value={text}
                disabled={t_busy}
                onChange={handleChange}
                className="version-retention-input"
            />
            <IconButton title="Delete older versions" disabled={t_busy || !isValidKeepCount(text)} onClick={t_on_prune}>
                <Trash2 size={15} />
            </IconButton>
        </div>
    );
}

// ─── panel (data + actions) ──────────────────────────────────────────────────

function VersionHistoryPanel({
    file: t_file,
    scope: t_scope,
    onChanged: t_on_changed,
    canWrite: t_can_write,
    canDelete: t_can_delete,
}: Required<VersionHistoryProps>) {
    const { state, restore, download, prune, setKeepInput } = useFileVersionHistory({
        file: t_file,
        scope: t_scope,
        onChanged: t_on_changed,
    });
    const { versions, loading, busyVersionNo: busy_version_no, error, keepInput: keep_input } = state;
    const busy = busy_version_no !== null;

    const handleRestore = (t_version: FileVersion) => {
        const confirmed = window.confirm(`Restore version ${t_version.version_no}? It becomes a new current version; nothing is lost.`);
        if (confirmed) void restore(t_version);
    };

    const handlePrune = () => {
        const keep = normalizeKeepCount(keep_input);
        const confirmed = window.confirm(`Permanently delete all but the newest ${keep} versions? This cannot be undone.`);
        if (confirmed) void prune();
    };

    return (
        <>
            <StorageSavings versions={versions} />

            {error && (
                <p role="alert" className="text-sm mb-2 break-words version-history-error">
                    {error}
                </p>
            )}
            {loading && <p className="text-sm text-muted-foreground">Loading versions…</p>}
            {!loading && !error && versions.length === 0 && (
                <p className="text-sm text-muted-foreground">
                    No history yet. Uploading a replacement to this file's path creates a new version.
                </p>
            )}

            {versions.length > 0 && (
                <div className="flex flex-col gap-2">
                    {versions.map((t_version) => (
                        <VersionRow
                            key={t_version.version_id}
                            version={t_version}
                            busy={busy}
                            canWrite={t_can_write}
                            onDownload={(t_item) => void download(t_item)}
                            onRestore={handleRestore}
                        />
                    ))}
                </div>
            )}

            {t_can_delete && versions.length > 1 && (
                <RetentionControl keepInput={keep_input} busy={busy} onKeepChange={setKeepInput} onPrune={handlePrune} />
            )}
        </>
    );
}

// ─── public entry: button + dropdown ─────────────────────────────────────────

export function VersionHistory({
    file: t_file,
    scope: t_scope = "personal",
    onChanged: t_on_changed,
    canWrite: t_can_write = true,
    canDelete: t_can_delete = true,
}: VersionHistoryProps) {
    const [open, setOpen] = useState(false);
    const region_id = useId();

    return (
        <section className="version-history" aria-label="File version history">
            <button
                type="button"
                className={`version-toggle${open ? " version-toggle--open" : ""}`}
                aria-expanded={open}
                aria-controls={region_id}
                onClick={() => setOpen((t_prev) => !t_prev)}
            >
                <History size={16} />
                <span className="version-toggle-label">Version history</span>
                <ChevronDown size={16} className="version-toggle-chevron" />
            </button>

            {open && (
                <div id={region_id} className="version-dropdown">
                    <div className="flex justify-end mb-2">
                        <HelpLink topic="versionHistory" label="Versioning guide" compact={false} />
                    </div>
                    <VersionHistoryPanel
                        file={t_file}
                        scope={t_scope}
                        onChanged={t_on_changed ?? noop}
                        canWrite={t_can_write}
                        canDelete={t_can_delete}
                    />
                </div>
            )}
        </section>
    );
}

function noop(): void {}
