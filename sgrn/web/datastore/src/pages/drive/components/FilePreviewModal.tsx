import { useEffect, useState, useMemo, useRef, useCallback, Component, type ReactNode } from "react";
import { createPortal } from "react-dom";
import { X, Download, FileText, Loader2, Search, Image as ImageIcon, ChevronDown, Music } from "lucide-react";
import { decompress } from "fzstd";
import { Light as SyntaxHighlighter } from "react-syntax-highlighter";
import { vs2015 } from "react-syntax-highlighter/dist/esm/styles/hljs";
// Register only the languages we actually need – avoids crashes from missing Prism grammars
import langJson from "react-syntax-highlighter/dist/esm/languages/hljs/json";
import langJs from "react-syntax-highlighter/dist/esm/languages/hljs/javascript";
import langTs from "react-syntax-highlighter/dist/esm/languages/hljs/typescript";
import langPy from "react-syntax-highlighter/dist/esm/languages/hljs/python";
import langCpp from "react-syntax-highlighter/dist/esm/languages/hljs/cpp";
import langCss from "react-syntax-highlighter/dist/esm/languages/hljs/css";
import langHtml from "react-syntax-highlighter/dist/esm/languages/hljs/xml"; // hljs uses xml for html
import langYaml from "react-syntax-highlighter/dist/esm/languages/hljs/yaml";
import langBash from "react-syntax-highlighter/dist/esm/languages/hljs/bash";
import langMarkdown from "react-syntax-highlighter/dist/esm/languages/hljs/markdown";
import langPlaintext from "react-syntax-highlighter/dist/esm/languages/hljs/plaintext";
import type { DriveFile } from "@sgrn/types";
import { fetchDriveFileContent, type StorageScope } from "@/pages/drive/api";
import { isError } from "@sgrn/types";
import { DropdownMenu, DropdownMenuContent, DropdownMenuItem, DropdownMenuTrigger } from "@/components/ui/dropdown-menu";

SyntaxHighlighter.registerLanguage("json", langJson);
SyntaxHighlighter.registerLanguage("javascript", langJs);
SyntaxHighlighter.registerLanguage("typescript", langTs);
SyntaxHighlighter.registerLanguage("python", langPy);
SyntaxHighlighter.registerLanguage("cpp", langCpp);
SyntaxHighlighter.registerLanguage("css", langCss);
SyntaxHighlighter.registerLanguage("html", langHtml);
SyntaxHighlighter.registerLanguage("xml", langHtml);
SyntaxHighlighter.registerLanguage("yaml", langYaml);
SyntaxHighlighter.registerLanguage("bash", langBash);
SyntaxHighlighter.registerLanguage("markdown", langMarkdown);
SyntaxHighlighter.registerLanguage("plaintext", langPlaintext);

// ─── Error Boundary ──────────────────────────────────────────────────────────
// Catches any rendering crash inside the highlighter and shows a plain <pre>
// instead of white-screening the whole app.
interface EBState {
    crashed: boolean;
}
class HighlightBoundary extends Component<{ children: ReactNode; fallback: ReactNode }, EBState> {
    state: EBState = { crashed: false };
    static getDerivedStateFromError() {
        return { crashed: true };
    }
    render() {
        return this.state.crashed ? this.props.fallback : this.props.children;
    }
}

// ─── Helpers ─────────────────────────────────────────────────────────────────

interface FilePreviewModalProps {
    isOpen: boolean;
    file: DriveFile | null;
    currentScope: StorageScope;
    onClose: () => void;
    onDownload: (file: DriveFile) => void;
}

const TEXT_EXTENSIONS = [
    "txt",
    "md",
    "csv",
    "json",
    "js",
    "ts",
    "tsx",
    "jsx",
    "py",
    "cpp",
    "c",
    "h",
    "hpp",
    "css",
    "html",
    "xml",
    "yaml",
    "yml",
    "log",
    "sh",
    "bat",
];
const IMAGE_EXTENSIONS = ["jpg", "jpeg", "png", "gif", "webp", "svg", "bmp", "ico"];
const VIDEO_EXTENSIONS = ["mp4", "webm", "ogg", "mov", "avi", "mkv"];
const AUDIO_EXTENSIONS = ["mp3", "wav", "ogg", "flac", "aac", "m4a", "opus"];

// Syntax-highlighting very large files freezes the main thread. Beyond this
// size we show a plain, truncated <pre> instead of tokenising the whole file.
const MAX_PREVIEW_CHARS = 500_000;

function getExtension(t_filename: string): string {
    return t_filename.split(".").pop()?.toLowerCase() || "";
}

function isTextFile(t_filename: string): boolean {
    const ext = getExtension(t_filename);
    if (TEXT_EXTENSIONS.includes(ext)) return true;
    if (t_filename.endsWith(".json.zst") || t_filename.endsWith(".txt.zst") || ext === "zst") return true;
    return false;
}

function isImageFile(t_filename: string): boolean {
    return IMAGE_EXTENSIONS.includes(getExtension(t_filename));
}

function isPdfFile(t_filename: string): boolean {
    return getExtension(t_filename) === "pdf";
}

function isVideoFile(t_filename: string): boolean {
    return VIDEO_EXTENSIONS.includes(getExtension(t_filename));
}

function isAudioFile(t_filename: string): boolean {
    return AUDIO_EXTENSIONS.includes(getExtension(t_filename));
}

function getMimeType(t_filename: string): string {
    const ext = getExtension(t_filename);
    const map: Record<string, string> = {
        // images
        svg: "image/svg+xml",
        jpg: "image/jpeg",
        jpeg: "image/jpeg",
        png: "image/png",
        gif: "image/gif",
        webp: "image/webp",
        bmp: "image/bmp",
        ico: "image/x-icon",
        // pdf
        pdf: "application/pdf",
        // video
        mp4: "video/mp4",
        webm: "video/webm",
        ogv: "video/ogg",
        mov: "video/quicktime",
        avi: "video/x-msvideo",
        mkv: "video/x-matroska",
        // audio
        mp3: "audio/mpeg",
        wav: "audio/wav",
        ogg: "audio/ogg",
        flac: "audio/flac",
        aac: "audio/aac",
        m4a: "audio/mp4",
        opus: "audio/opus",
    };
    return map[ext] ?? "application/octet-stream";
}

function getLanguage(t_filename: string): string {
    const ext = getExtension(t_filename);
    if (t_filename.endsWith(".json") || t_filename.endsWith(".json.zst")) return "json";
    if (ext === "js" || ext === "jsx") return "javascript";
    if (ext === "ts" || ext === "tsx") return "typescript";
    if (ext === "py") return "python";
    if (ext === "cpp" || ext === "c" || ext === "h" || ext === "hpp") return "cpp";
    if (ext === "css") return "css";
    if (ext === "html") return "html";
    if (ext === "xml") return "xml";
    if (ext === "yaml" || ext === "yml") return "yaml";
    if (ext === "sh" || ext === "bat") return "bash";
    if (ext === "md") return "markdown";
    return "plaintext";
}

// ─── Component ───────────────────────────────────────────────────────────────

type PreviewMedia = { url: string; kind: "image" | "pdf" | "video" | "audio" };

// Minimal shape of the lazily-loaded `jsonpath` module (it ships no types).
interface JsonPathEngine {
    query(t_object: unknown, t_path: string): unknown;
}

export function FilePreviewModal({
    isOpen: t_is_open,
    file: t_file,
    currentScope: t_current_scope,
    onClose: t_on_close,
    onDownload: t_on_download,
}: FilePreviewModalProps) {
    const [loading, setLoading] = useState(false);
    const [content, setContent] = useState<string | null>(null);
    const [error, setError] = useState<string | null>(null);
    const [media, setMedia] = useState<PreviewMedia | null>(null);
    const [parsed_json, setParsedJson] = useState<unknown | null>(null);
    const [json_query, setJsonQuery] = useState<string>("");
    const [was_decompressed, setWasDecompressed] = useState(false);
    const [jp_loader, setJpLoader] = useState<JsonPathEngine | null>(null);
    const object_url_ref = useRef<string | null>(null);

    const releaseObjectUrl = useCallback(() => {
        if (object_url_ref.current) {
            URL.revokeObjectURL(object_url_ref.current);
            object_url_ref.current = null;
        }
    }, []);

    // Lazily load jsonpath only when the user starts typing a query
    useEffect(() => {
        if (json_query && !jp_loader) {
            import("jsonpath")
                .then((t_m) => setJpLoader(() => (t_m.default ?? t_m) as unknown as JsonPathEngine))
                .catch(() => console.error("Failed to load jsonpath"));
        }
    }, [json_query, jp_loader]);

    // Escape to close + lock page scroll while open
    useEffect(() => {
        if (!t_is_open) return;
        const onKey = (t_e: KeyboardEvent) => {
            if (t_e.key === "Escape") t_on_close();
        };
        const prev_overflow = document.body.style.overflow;
        document.body.style.overflow = "hidden";
        window.addEventListener("keydown", onKey);
        return () => {
            window.removeEventListener("keydown", onKey);
            document.body.style.overflow = prev_overflow;
        };
    }, [t_is_open, t_on_close]);

    // Load content whenever the modal opens or the file changes
    useEffect(() => {
        setContent(null);
        setError(null);
        setMedia(null);
        setParsedJson(null);
        setJsonQuery("");
        setWasDecompressed(false);

        if (!t_is_open || !t_file) {
            setLoading(false);
            return;
        }

        const kind: PreviewMedia["kind"] | null = isImageFile(t_file.name)
            ? "image"
            : isPdfFile(t_file.name)
              ? "pdf"
              : isVideoFile(t_file.name)
                ? "video"
                : isAudioFile(t_file.name)
                  ? "audio"
                  : null;

        if (!kind && !isTextFile(t_file.name)) {
            setLoading(false);
            setError("Preview is not available for this file type.");
            return;
        }

        let cancelled = false;
        setLoading(true);

        (async () => {
            // For plain (non-zstd) text files larger than 1 MB, fetch only the preview window
            // so opening a large log/JSON file does not download and decode the entire file.
            const max_bytes =
                !kind && !t_file.name.endsWith(".zst") && t_file.size > MAX_PREVIEW_CHARS * 2 ? MAX_PREVIEW_CHARS * 2 : undefined;
            const result = await fetchDriveFileContent(t_file.path, t_current_scope, max_bytes);
            if (cancelled) return;
            if (isError(result)) {
                setError(result.error);
                setLoading(false);
                return;
            }
            const buffer = result.data;

            const view = new Uint8Array(buffer);
            // Zstd magic: 0x28 0xB5 0x2F 0xFD — sniff for every preview kind,
            // not just text: an object stored compressed must never reach the
            // media blob, or the PDF viewer (native iframe) renders a blank
            // page instead of the document.
            const is_zstd = view.length >= 4 && view[0] === 0x28 && view[1] === 0xb5 && view[2] === 0x2f && view[3] === 0xfd;
            let bytes: Uint8Array<ArrayBuffer> = view;
            if (is_zstd) {
                try {
                    bytes = decompress(view) as unknown as Uint8Array<ArrayBuffer>;
                } catch {
                    setError("Failed to decompress file.");
                    setLoading(false);
                    return;
                }
            }

            if (kind) {
                const url = URL.createObjectURL(new Blob([bytes], { type: getMimeType(t_file.name) }));
                object_url_ref.current = url;
                setMedia({ url, kind });
                setLoading(false);
                return;
            }

            let text = new TextDecoder("utf-8").decode(bytes);
            let json: unknown = null;
            if (!max_bytes && text.length <= MAX_PREVIEW_CHARS && (t_file.name.endsWith(".json") || t_file.name.endsWith(".json.zst"))) {
                try {
                    json = JSON.parse(text);
                    text = JSON.stringify(json, null, 2);
                } catch {
                    /* leave as-is */
                }
            }

            setWasDecompressed(is_zstd);
            setParsedJson(json);
            setContent(text);
            setLoading(false);
        })();

        return () => {
            cancelled = true;
            releaseObjectUrl();
        };
    }, [t_is_open, t_file, t_current_scope, releaseObjectUrl]);

    const display_content = useMemo(() => {
        if (!parsed_json || !json_query) return content;
        if (!jp_loader) return `// Loading JSONPath engine...\n\n${content}`;
        try {
            return JSON.stringify(jp_loader.query(parsed_json, json_query), null, 2);
        } catch (e) {
            return `// Invalid JSONPath query: ${e}\n\n${content}`;
        }
    }, [content, parsed_json, json_query, jp_loader]);

    const is_truncated = display_content != null && display_content.length > MAX_PREVIEW_CHARS;
    const preview_text = is_truncated ? display_content!.slice(0, MAX_PREVIEW_CHARS) : display_content;

    const handleDownloadDecompressed = () => {
        if (!content || !t_file) return;
        const url = URL.createObjectURL(new Blob([content], { type: "text/plain" }));
        const a = document.createElement("a");
        a.href = url;
        a.download = t_file.name.endsWith(".zst") ? t_file.name.slice(0, -4) : t_file.name;
        document.body.appendChild(a);
        a.click();
        document.body.removeChild(a);
        URL.revokeObjectURL(url);
    };

    if (!t_is_open || !t_file) return null;

    const lang = getLanguage(t_file.name);
    const HeaderIcon = isImageFile(t_file.name) || isVideoFile(t_file.name) ? ImageIcon : FileText;

    return createPortal(
        <div
            className="preview-modal-overlay"
            role="presentation"
            onMouseDown={(t_e) => {
                if (t_e.target === t_e.currentTarget) t_on_close();
            }}
        >
            <div className="preview-modal-window" role="dialog" aria-modal="true" aria-label={`Preview of ${t_file.name}`}>
                <div className="preview-modal-header">
                    <div className="preview-modal-title">
                        <HeaderIcon size={16} />
                        <span>{t_file.name}</span>
                    </div>

                    <div className="preview-modal-actions">
                        {parsed_json != null && (
                            <label className="preview-modal-search">
                                <Search size={14} />
                                <input
                                    type="text"
                                    placeholder="JSONPath query (e.g. $.users[0])"
                                    value={json_query}
                                    onChange={(t_e) => setJsonQuery(t_e.target.value)}
                                />
                            </label>
                        )}

                        {was_decompressed ? (
                            <DropdownMenu>
                                <DropdownMenuTrigger className="preview-modal-download">
                                    <Download size={14} />
                                    <span>DOWNLOAD</span>
                                    <ChevronDown size={14} />
                                </DropdownMenuTrigger>
                                <DropdownMenuContent align="end" className="preview-modal-menu">
                                    <DropdownMenuItem className="preview-modal-menu-item" onClick={handleDownloadDecompressed}>
                                        Download Decompressed
                                    </DropdownMenuItem>
                                    <DropdownMenuItem className="preview-modal-menu-item" onClick={() => t_on_download(t_file)}>
                                        Download Original (.zst)
                                    </DropdownMenuItem>
                                </DropdownMenuContent>
                            </DropdownMenu>
                        ) : (
                            <button type="button" className="preview-modal-download" onClick={() => t_on_download(t_file)}>
                                <Download size={14} />
                                <span>DOWNLOAD</span>
                            </button>
                        )}

                        <button
                            type="button"
                            className="preview-modal-close"
                            onClick={t_on_close}
                            aria-label="Close preview"
                            title="Close (Esc)"
                        >
                            <X size={18} />
                        </button>
                    </div>
                </div>

                <div className="preview-modal-content">
                    {loading ? (
                        <div className="preview-modal-loading">
                            <Loader2 size={32} className="drive-spin" />
                            <span>Loading...</span>
                        </div>
                    ) : error ? (
                        <div className="preview-modal-error">
                            <div className="preview-modal-error-msg">{error}</div>
                        </div>
                    ) : media?.kind === "image" ? (
                        <div className="preview-modal-media">
                            <img src={media.url} alt={t_file.name} />
                        </div>
                    ) : media?.kind === "pdf" ? (
                        <iframe className="preview-modal-pdf" src={media.url} title={t_file.name} />
                    ) : media?.kind === "video" ? (
                        <div className="preview-modal-media">
                            <video src={media.url} controls />
                        </div>
                    ) : media?.kind === "audio" ? (
                        <div className="preview-modal-media preview-modal-audio">
                            <Music size={40} />
                            <span>{t_file.name}</span>
                            <audio src={media.url} controls />
                        </div>
                    ) : content !== null ? (
                        <div className="preview-modal-scroll">
                            {is_truncated ? (
                                <>
                                    <div className="preview-modal-truncated">
                                        Preview truncated to {MAX_PREVIEW_CHARS.toLocaleString()} characters. Download the file to view it
                                        in full.
                                    </div>
                                    <pre className="preview-modal-plain">{preview_text}</pre>
                                </>
                            ) : (
                                <HighlightBoundary fallback={<pre className="preview-modal-plain">{preview_text}</pre>}>
                                    <SyntaxHighlighter
                                        language={lang}
                                        style={vs2015}
                                        showLineNumbers={true}
                                        wrapLines={true}
                                        wrapLongLines={false}
                                        customStyle={{
                                            margin: 0,
                                            padding: "1rem 1.25rem",
                                            fontSize: "13px",
                                            fontFamily:
                                                'ui-monospace, SFMono-Regular, Menlo, Monaco, Consolas, "Liberation Mono", "Courier New", monospace',
                                            background: "transparent",
                                            minHeight: "100%",
                                        }}
                                        lineNumberStyle={{
                                            minWidth: "3.5em",
                                            paddingRight: "1em",
                                            color: "#858585",
                                            textAlign: "right",
                                            borderRight: "1px solid #404040",
                                            marginRight: "1.5em",
                                        }}
                                    >
                                        {preview_text!}
                                    </SyntaxHighlighter>
                                </HighlightBoundary>
                            )}
                        </div>
                    ) : null}
                </div>
            </div>
        </div>,
        document.body,
    );
}
