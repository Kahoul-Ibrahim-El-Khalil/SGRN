// @/pages/drive/components/DriveBar.tsx
//
// Combined drive header + toolbar (formerly DriveHeader and DriveToolbar).
// One .drive-toolbar-row bar (scope tabs, view toggle, stretch search,
// actions) with the breadcrumb on its own line underneath.
//
// Layout of this file:
//   ScopeTabs      – Personal / Domains for everyone, Services / Users for admins
//   ViewToggle     – grid / list
//   SearchBox      – listing search
//   SortMenu       – sort key dropdown
//   UploadButtons  – new folder, upload folder / files (+ hidden inputs)
//   EncryptToggle  – encryption-at-rest default for uploads
//   DriveBar       – composes the pieces above

import type { InputHTMLAttributes, RefObject, ChangeEvent } from "react";
import {
    Shield,
    LayoutGrid,
    List,
    Search,
    Folder,
    FolderPlus,
    Upload,
    RefreshCw,
    ArrowUpDown,
    ArrowUp,
    ArrowDown,
    Check,
    Lock,
} from "lucide-react";
import type { StorageScope, DriveSortKey, DriveSortOrder } from "@/pages/drive/api";
import type { DirectoryListing } from "@sgrn/types";
import type { DriveCapabilities } from "@/pages/drive/types";
import { Breadcrumb } from "@/pages/drive/components/Breadcrumb";
import { DropdownMenu, DropdownMenuContent, DropdownMenuItem, DropdownMenuTrigger } from "@/components/ui/dropdown-menu";
import { HelpLink } from "@/components/HelpLink";

const DIRECTORY_INPUT_ATTRIBUTES: InputHTMLAttributes<HTMLInputElement> & { webkitdirectory: string } = {
    webkitdirectory: "",
};

const SORT_LABELS: Record<DriveSortKey, string> = {
    name: "Name",
    size: "Size",
    modified: "Modified",
};

type ViewMode = "grid" | "list";

interface ScopeTabConfig {
    scope: StorageScope;
    label: string;
    adminOnly: boolean;
}

/**
 * Domains are visible to every signed-in user (the datastore decides which
 * domains they can actually open); services and the users namespace stay
 * admin-only.
 */
const SCOPE_TABS: readonly ScopeTabConfig[] = [
    { scope: "personal", label: "Personal", adminOnly: false },
    { scope: "automated_services", label: "Services", adminOnly: true },
    { scope: "users", label: "Users", adminOnly: true },
    { scope: "domains", label: "Domains", adminOnly: false },
];

const WRITE_DENIED_TITLE = "Write permission denied in this workspace";

// ─── pieces ──────────────────────────────────────────────────────────────────

interface ScopeTabsProps {
    currentScope: StorageScope;
    isAdmin: boolean;
    onSwitchScope: (scope: StorageScope) => void;
}

function ScopeTabs({ currentScope: t_current_scope, isAdmin: t_is_admin, onSwitchScope: t_on_switch_scope }: ScopeTabsProps) {
    const visible_tabs = SCOPE_TABS.filter((t_tab) => t_is_admin || !t_tab.adminOnly);

    return (
        <div className="drive-scope-tabs">
            {visible_tabs.map(({ scope: t_scope, label: t_label }) => (
                <button
                    key={t_scope}
                    type="button"
                    onClick={() => t_on_switch_scope(t_scope)}
                    className={`drive-scope-btn ${t_current_scope === t_scope ? "drive-scope-btn-active" : ""}`}
                >
                    {t_scope !== "personal" && <Shield size={14} />}
                    <span>{t_label}</span>
                </button>
            ))}
        </div>
    );
}

function ViewToggle({
    viewMode: t_view_mode,
    onSetViewMode: t_on_set_view_mode,
}: {
    viewMode: ViewMode;
    onSetViewMode: (mode: ViewMode) => void;
}) {
    const options: { mode: ViewMode; title: string; icon: typeof LayoutGrid }[] = [
        { mode: "grid", title: "Grid view", icon: LayoutGrid },
        { mode: "list", title: "List view", icon: List },
    ];

    return (
        <div className="drive-view-toggle" role="group" aria-label="View mode">
            {options.map(({ mode: t_mode, title: t_title, icon: Icon }) => (
                <button
                    key={t_mode}
                    type="button"
                    onClick={() => t_on_set_view_mode(t_mode)}
                    className={`drive-view-btn${t_view_mode === t_mode ? " drive-view-btn-active" : ""}`}
                    title={t_title}
                    aria-pressed={t_view_mode === t_mode}
                >
                    <Icon size={16} />
                </button>
            ))}
        </div>
    );
}

function SearchBox({ value: t_value, onChange: t_on_change }: { value: string; onChange: (query: string) => void }) {
    return (
        <div className="drive-search-wrapper">
            <Search size={16} className="drive-search-icon" />
            <input
                type="search"
                placeholder="Search files and folders"
                className="drive-search-input"
                value={t_value}
                onChange={(t_e) => t_on_change(t_e.target.value)}
                aria-label="Search files and folders"
            />
        </div>
    );
}

interface SortMenuProps {
    sortBy: DriveSortKey;
    sortOrder: DriveSortOrder;
    onSort: (key: DriveSortKey) => void;
}

function SortMenu({ sortBy: t_sort_by, sortOrder: t_sort_order, onSort: t_on_sort }: SortMenuProps) {
    return (
        <DropdownMenu>
            <DropdownMenuTrigger asChild>
                <button
                    type="button"
                    className="btn-industrial-secondary drive-toolbar-btn"
                    title="Sort listing"
                    aria-label={`Sorted by ${SORT_LABELS[t_sort_by]}, ${t_sort_order === "asc" ? "ascending" : "descending"}`}
                >
                    <ArrowUpDown size={16} />
                    <span>{SORT_LABELS[t_sort_by]}</span>
                    {t_sort_order === "asc" ? <ArrowUp size={14} /> : <ArrowDown size={14} />}
                </button>
            </DropdownMenuTrigger>
            <DropdownMenuContent align="start" className="w-44 bg-popover border-border text-popover-foreground shadow-xl">
                {(Object.keys(SORT_LABELS) as DriveSortKey[]).map((t_key) => (
                    <DropdownMenuItem
                        key={t_key}
                        className="cursor-pointer hover:bg-foreground/5 focus:bg-foreground/5 py-2"
                        onClick={() => t_on_sort(t_key)}
                    >
                        <span className="flex-1">{SORT_LABELS[t_key]}</span>
                        {t_sort_by === t_key && <Check size={14} className="text-primary" />}
                    </DropdownMenuItem>
                ))}
            </DropdownMenuContent>
        </DropdownMenu>
    );
}

interface UploadButtonsProps {
    canWrite: boolean;
    uploading: boolean;
    fileInputRef: RefObject<HTMLInputElement | null>;
    folderInputRef: RefObject<HTMLInputElement | null>;
    onNewFolder: () => void;
    onFileChange: (e: ChangeEvent<HTMLInputElement>) => void;
    onFolderChange: (e: ChangeEvent<HTMLInputElement>) => void;
}

function UploadButtons({
    canWrite: t_can_write,
    uploading: t_uploading,
    fileInputRef: t_file_input_ref,
    folderInputRef: t_folder_input_ref,
    onNewFolder: t_on_new_folder,
    onFileChange: t_on_file_change,
    onFolderChange: t_on_folder_change,
}: UploadButtonsProps) {
    return (
        <>
            <button
                type="button"
                onClick={t_on_new_folder}
                disabled={!t_can_write}
                className="btn-industrial-secondary drive-toolbar-btn"
                title={t_can_write ? "Create folder" : WRITE_DENIED_TITLE}
            >
                <FolderPlus size={16} />
                <span>New folder</span>
            </button>

            <button
                type="button"
                onClick={() => t_folder_input_ref.current?.click()}
                disabled={t_uploading || !t_can_write}
                className="btn-industrial-secondary drive-toolbar-btn"
                title={t_can_write ? "Upload folder" : WRITE_DENIED_TITLE}
            >
                <Folder size={16} />
                <span>Upload folder</span>
            </button>
            <input
                ref={t_folder_input_ref}
                type="file"
                {...DIRECTORY_INPUT_ATTRIBUTES}
                className="drive-hidden-input"
                onChange={t_on_folder_change}
            />

            <button
                type="button"
                onClick={() => t_file_input_ref.current?.click()}
                disabled={t_uploading || !t_can_write}
                className="btn-industrial-primary drive-toolbar-btn"
                title={t_can_write ? "Upload files" : WRITE_DENIED_TITLE}
            >
                <Upload size={16} />
                <span>Upload files</span>
            </button>
            <input ref={t_file_input_ref} type="file" multiple className="drive-hidden-input" onChange={t_on_file_change} />
        </>
    );
}

function EncryptToggle({ enabled: t_enabled, onToggle: t_on_toggle }: { enabled: boolean; onToggle: () => void }) {
    return (
        <button
            type="button"
            onClick={t_on_toggle}
            className={`btn-industrial-secondary drive-toolbar-btn ${t_enabled ? "text-amber-500 border-amber-500/40 bg-amber-500/10" : ""}`}
            title={t_enabled ? "Encryption-at-rest: ON (AES-256-GCM)" : "Encryption-at-rest: OFF (Plaintext)"}
            aria-label="Toggle upload encryption"
            aria-pressed={t_enabled}
        >
            <Lock size={15} />
            <span>{t_enabled ? "Encrypted" : "Plaintext"}</span>
        </button>
    );
}

// ─── bar ─────────────────────────────────────────────────────────────────────

interface DriveBarProps {
    currentPath: string;
    trail: DirectoryListing["trail"];
    onNavigate: (path: string) => void;
    currentScope: StorageScope;
    isAdmin: boolean;
    onSwitchScope: (scope: StorageScope) => void;
    viewMode: ViewMode;
    uploading: boolean;
    loading: boolean;
    searchQuery: string;
    fileInputRef: RefObject<HTMLInputElement | null>;
    folderInputRef: RefObject<HTMLInputElement | null>;
    onSetViewMode: (mode: ViewMode) => void;
    onNewFolder: () => void;
    onFileChange: (e: ChangeEvent<HTMLInputElement>) => void;
    onFolderChange: (e: ChangeEvent<HTMLInputElement>) => void;
    onSearch: (q: string) => void;
    onRefresh: () => void;
    sortBy: DriveSortKey;
    sortOrder: DriveSortOrder;
    onSort: (key: DriveSortKey) => void;
    capabilities?: DriveCapabilities;
    encryptUploads?: boolean;
    onToggleEncrypt?: () => void;
}

export function DriveBar({
    currentPath: t_current_path,
    trail: t_trail,
    onNavigate: t_on_navigate,
    currentScope: t_current_scope,
    isAdmin: t_is_admin,
    onSwitchScope: t_on_switch_scope,
    viewMode: t_view_mode,
    uploading: t_uploading,
    loading: t_loading,
    searchQuery: t_search_query,
    fileInputRef: t_file_input_ref,
    folderInputRef: t_folder_input_ref,
    onSetViewMode: t_on_set_view_mode,
    onNewFolder: t_on_new_folder,
    onFileChange: t_on_file_change,
    onFolderChange: t_on_folder_change,
    onSearch: t_on_search,
    onRefresh: t_on_refresh,
    sortBy: t_sort_by,
    sortOrder: t_sort_order,
    onSort: t_on_sort,
    capabilities: t_capabilities,
    encryptUploads: t_encrypt_uploads = false,
    onToggleEncrypt: t_on_toggle_encrypt,
}: DriveBarProps) {
    const canWrite = t_capabilities?.can_write !== false;

    return (
        <div className="drive-bar">
            <div className="drive-toolbar-row">
                <ScopeTabs currentScope={t_current_scope} isAdmin={t_is_admin} onSwitchScope={t_on_switch_scope} />
                <ViewToggle viewMode={t_view_mode} onSetViewMode={t_on_set_view_mode} />
                <SearchBox value={t_search_query} onChange={t_on_search} />

                <div className="drive-toolbar-actions">
                    <SortMenu sortBy={t_sort_by} sortOrder={t_sort_order} onSort={t_on_sort} />
                    <UploadButtons
                        canWrite={canWrite}
                        uploading={t_uploading}
                        fileInputRef={t_file_input_ref}
                        folderInputRef={t_folder_input_ref}
                        onNewFolder={t_on_new_folder}
                        onFileChange={t_on_file_change}
                        onFolderChange={t_on_folder_change}
                    />
                    {t_on_toggle_encrypt && <EncryptToggle enabled={t_encrypt_uploads} onToggle={t_on_toggle_encrypt} />}
                    <button
                        type="button"
                        onClick={t_on_refresh}
                        className="btn-industrial-secondary drive-toolbar-btn drive-refresh-btn"
                        title="Refresh"
                        aria-label="Refresh listing"
                    >
                        <RefreshCw size={16} className={t_loading ? "drive-spin" : ""} />
                    </button>
                    <HelpLink topic="driveWorkspace" />
                </div>
            </div>

            <div className="drive-breadcrumb-row">
                <Breadcrumb path={t_current_path} trail={t_trail} onNavigate={t_on_navigate} />
            </div>
        </div>
    );
}
