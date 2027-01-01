import React from "react";
import { Upload, Download, CheckCircle2, AlertCircle, X, Pause, Play, ChevronDown, ChevronUp, FileText } from "lucide-react";

export interface UploadProgressItem {
    id: string;
    fileName: string;
    fileSize: number;
    status: "uploading" | "paused" | "completed" | "error";
    percent: number;
    uploadedChunks?: number;
    totalChunks?: number;
    errorMessage?: string;
    uploadedBytes?: number;
    direction?: "upload" | "download";
    uploadId?: string;
}

interface UploadProgressPanelProps {
    items: UploadProgressItem[];
    onCancel?: (id: string) => void;
    onPauseToggle?: (id: string) => void;
    onClearCompleted?: () => void;
}

function formatTransferSize(t_bytes: number): string {
    if (!Number.isFinite(t_bytes) || t_bytes <= 0) return "0 B";
    const units = ["B", "KB", "MB", "GB", "TB"] as const;
    const index = Math.min(Math.floor(Math.log(t_bytes) / Math.log(1024)), units.length - 1);
    return `${Number((t_bytes / 1024 ** index).toFixed(1))} ${units[index]}`;
}

function TransferItem({
    item: t_item,
    onCancel: t_on_cancel,
    onPauseToggle: t_on_pause_toggle,
}: {
    item: UploadProgressItem;
    onCancel?: (id: string) => void;
    onPauseToggle?: (id: string) => void;
}): React.ReactElement {
    const percent = t_item.status === "completed" ? 100 : Math.min(100, Math.max(0, Number.isFinite(t_item.percent) ? t_item.percent : 0));
    const transferred = t_item.uploadedBytes ?? Math.round((t_item.fileSize * percent) / 100);

    return (
        <div className="transfer-panel-item">
            <div className="transfer-panel-item-header">
                <div className="transfer-panel-file-info">
                    {t_item.direction === "download" ? (
                        <Download className="transfer-panel-file-icon" size={15} />
                    ) : (
                        <FileText className="transfer-panel-file-icon" size={15} />
                    )}
                    <span className="transfer-panel-file-name" title={t_item.fileName}>
                        {t_item.fileName}
                    </span>
                </div>
                <div className="transfer-panel-status-group">
                    {t_item.status === "uploading" && (
                        <span className="transfer-panel-badge transfer-panel-badge-uploading">{percent}%</span>
                    )}
                    {t_item.status === "completed" && <CheckCircle2 className="transfer-panel-badge-success" size={15} />}
                    {t_item.status === "error" && <AlertCircle className="transfer-panel-badge-error" size={15} />}
                    {t_item.status === "paused" && <span className="transfer-panel-badge transfer-panel-badge-paused">PAUSED</span>}
                    {t_on_pause_toggle && (t_item.status === "uploading" || t_item.status === "paused") && (
                        <button
                            type="button"
                            onClick={() => t_on_pause_toggle(t_item.id)}
                            className="transfer-panel-btn-icon"
                            title={t_item.status === "paused" ? "Resume" : "Pause"}
                        >
                            {t_item.status === "paused" ? <Play size={14} /> : <Pause size={14} />}
                        </button>
                    )}
                    {t_on_cancel && (t_item.status === "uploading" || t_item.status === "paused") && (
                        <button
                            type="button"
                            onClick={() => t_on_cancel(t_item.id)}
                            className="transfer-panel-btn-icon"
                            title="Cancel transfer"
                        >
                            <X size={14} />
                        </button>
                    )}
                </div>
            </div>
            <div
                className="transfer-panel-progress-bg"
                role="progressbar"
                aria-label={`${t_item.direction === "download" ? "Download" : "Upload"} progress for ${t_item.fileName}`}
                aria-valuemin={0}
                aria-valuemax={100}
                aria-valuenow={percent}
            >
                <div
                    className={`transfer-panel-progress-fill ${t_item.status === "completed" ? "transfer-panel-progress-fill-completed" : t_item.status === "error" ? "transfer-panel-progress-fill-error" : t_item.status === "paused" ? "transfer-panel-progress-fill-paused" : "transfer-panel-progress-fill-active"}`}
                    style={{ "--progress": `${percent}%` } as React.CSSProperties}
                />
            </div>
            <div className="transfer-panel-meta">
                <span>
                    {formatTransferSize(transferred)} / {formatTransferSize(t_item.fileSize)}
                </span>
                <span>
                    {t_item.status === "uploading" &&
                        (t_item.direction === "download"
                            ? "Downloading..."
                            : t_item.uploadedChunks && t_item.totalChunks
                              ? `Chunk ${t_item.uploadedChunks}/${t_item.totalChunks}`
                              : "Uploading...")}
                    {t_item.status === "completed" && "Done"}
                    {t_item.status === "error" && (t_item.errorMessage || "Failed")}
                    {t_item.status === "paused" && "Paused"}
                </span>
            </div>
        </div>
    );
}

export const UploadProgressPanel: React.FC<UploadProgressPanelProps> = ({
    items: t_items,
    onCancel: t_on_cancel,
    onPauseToggle: t_on_pause_toggle,
    onClearCompleted: t_on_clear_completed,
}) => {
    const [collapsed, setCollapsed] = React.useState(false);

    if (t_items.length === 0) return null;

    const active_count = t_items.filter((t_i) => t_i.status === "uploading" || t_i.status === "paused").length;
    const completed_count = t_items.filter((t_i) => t_i.status === "completed").length;
    const has_downloads = t_items.some((t_i) => t_i.direction === "download");
    const has_uploads = t_items.some((t_i) => t_i.direction !== "download");

    const title_text = has_uploads && has_downloads ? "Transfers" : has_downloads ? "Downloads" : "Uploads";

    return (
        <div className="transfer-panel-root">
            {/* Header */}
            <div className="transfer-panel-header">
                <div className="transfer-panel-title">
                    {has_downloads && !has_uploads ? (
                        <Download className={active_count > 0 ? "transfer-panel-icon-active" : ""} size={16} />
                    ) : (
                        <Upload className={active_count > 0 ? "transfer-panel-icon-active" : ""} size={16} />
                    )}
                    <span>
                        {title_text} ({active_count > 0 ? `${active_count} active` : `${completed_count} done`})
                    </span>
                </div>
                <div className="transfer-panel-actions">
                    {completed_count > 0 && t_on_clear_completed && (
                        <button type="button" onClick={t_on_clear_completed} className="transfer-panel-btn-action">
                            Clear finished
                        </button>
                    )}
                    <button
                        type="button"
                        onClick={() => setCollapsed(!collapsed)}
                        className="transfer-panel-btn-icon"
                        title={collapsed ? "Expand panel" : "Collapse panel"}
                    >
                        {collapsed ? <ChevronUp size={16} /> : <ChevronDown size={16} />}
                    </button>
                </div>
            </div>

            {/* List Body */}
            {!collapsed && (
                <div className="transfer-panel-body">
                    {t_items.map((t_item) => (
                        <TransferItem key={t_item.id} item={t_item} onCancel={t_on_cancel} onPauseToggle={t_on_pause_toggle} />
                    ))}
                </div>
            )}
        </div>
    );
};
