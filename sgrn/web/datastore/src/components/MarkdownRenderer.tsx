import { Fragment, useState, type ReactNode } from "react";
import { useNavigate } from "react-router-dom";
import { Check, Copy, ExternalLink } from "lucide-react";
import { Light as SyntaxHighlighter } from "react-syntax-highlighter";
import { vs2015 } from "react-syntax-highlighter/dist/esm/styles/hljs";
import langJson from "react-syntax-highlighter/dist/esm/languages/hljs/json";
import langJs from "react-syntax-highlighter/dist/esm/languages/hljs/javascript";
import langTs from "react-syntax-highlighter/dist/esm/languages/hljs/typescript";
import langPy from "react-syntax-highlighter/dist/esm/languages/hljs/python";
import langCpp from "react-syntax-highlighter/dist/esm/languages/hljs/cpp";
import langCss from "react-syntax-highlighter/dist/esm/languages/hljs/css";
import langHtml from "react-syntax-highlighter/dist/esm/languages/hljs/xml";
import langYaml from "react-syntax-highlighter/dist/esm/languages/hljs/yaml";
import langBash from "react-syntax-highlighter/dist/esm/languages/hljs/bash";
import langMarkdown from "react-syntax-highlighter/dist/esm/languages/hljs/markdown";
import langSql from "react-syntax-highlighter/dist/esm/languages/hljs/sql";
import langPlaintext from "react-syntax-highlighter/dist/esm/languages/hljs/plaintext";
import { resolveDocImageSrc, resolveInternalDocLink } from "@/docs/docsCatalog";

SyntaxHighlighter.registerLanguage("json", langJson);
SyntaxHighlighter.registerLanguage("javascript", langJs);
SyntaxHighlighter.registerLanguage("js", langJs);
SyntaxHighlighter.registerLanguage("typescript", langTs);
SyntaxHighlighter.registerLanguage("ts", langTs);
SyntaxHighlighter.registerLanguage("tsx", langTs);
SyntaxHighlighter.registerLanguage("python", langPy);
SyntaxHighlighter.registerLanguage("py", langPy);
SyntaxHighlighter.registerLanguage("cpp", langCpp);
SyntaxHighlighter.registerLanguage("c++", langCpp);
SyntaxHighlighter.registerLanguage("c", langCpp);
SyntaxHighlighter.registerLanguage("angelscript", langCpp);
SyntaxHighlighter.registerLanguage("css", langCss);
SyntaxHighlighter.registerLanguage("html", langHtml);
SyntaxHighlighter.registerLanguage("xml", langHtml);
SyntaxHighlighter.registerLanguage("yaml", langYaml);
SyntaxHighlighter.registerLanguage("yml", langYaml);
SyntaxHighlighter.registerLanguage("bash", langBash);
SyntaxHighlighter.registerLanguage("sh", langBash);
SyntaxHighlighter.registerLanguage("shell", langBash);
SyntaxHighlighter.registerLanguage("markdown", langMarkdown);
SyntaxHighlighter.registerLanguage("md", langMarkdown);
SyntaxHighlighter.registerLanguage("sql", langSql);
SyntaxHighlighter.registerLanguage("text", langPlaintext);
SyntaxHighlighter.registerLanguage("plaintext", langPlaintext);

interface MarkdownRendererProps {
    content: string;
    sourcePath: string;
    onNavigateInternal?: (articleId: string, hash?: string) => void;
}

function slugifyHeading(t_text: string): string {
    let cleaned = t_text.toLowerCase().replace(/`([^`]*)`/g, "$1");
    let prev: string;
    do {
        prev = cleaned;
        cleaned = cleaned.replace(/<[^>]+>/g, "");
    } while (cleaned !== prev);
    return cleaned
        .replace(/[^\p{L}\p{N}\s-]/gu, "")
        .trim()
        .replace(/\s+/g, "-")
        .replace(/-+/g, "-");
}

function CodeBlock({ language: t_language, code: t_code }: { language: string; code: string }) {
    const [copied, setCopied] = useState(false);

    const handleCopy = async () => {
        try {
            await navigator.clipboard.writeText(t_code);
            setCopied(true);
            setTimeout(() => setCopied(false), 1800);
        } catch {
            // Clipboard may be unavailable in restricted contexts
        }
    };

    const lang = t_language.toLowerCase() || "plaintext";

    return (
        <div className="docs-code-block">
            <div className="docs-code-header">
                <span className="font-mono">{lang}</span>
                <button type="button" onClick={handleCopy} className="docs-code-copy" title="Copy code">
                    {copied ? <Check size={12} /> : <Copy size={12} />}
                    <span>{copied ? "Copied" : "Copy"}</span>
                </button>
            </div>
            <SyntaxHighlighter
                language={lang}
                style={vs2015}
                customStyle={{
                    margin: 0,
                    padding: "0.75rem 1rem",
                    fontSize: "0.8125rem",
                    lineHeight: 1.5,
                    background: "#1b1d21",
                }}
                wrapLongLines
            >
                {t_code}
            </SyntaxHighlighter>
        </div>
    );
}

export function MarkdownRenderer({
    content: t_content,
    sourcePath: t_source_path,
    onNavigateInternal: t_on_navigate_internal,
}: MarkdownRendererProps) {
    const navigate = useNavigate();
    const heading_counts = new Map<string, number>();

    const handleInternalNav = (t_article_id: string, t_hash?: string) => {
        if (t_on_navigate_internal) {
            t_on_navigate_internal(t_article_id, t_hash);
            return;
        }
        const target_url = `/docs/${t_article_id}${t_hash ? `#${t_hash}` : ""}`;
        navigate(target_url);
    };

    const renderInline = (t_text: string, t_key_prefix: string): ReactNode[] => {
        const nodes: ReactNode[] = [];
        // Match images, links, inline code, bold, italic, strikethrough
        const token_re =
            /(!\[([^\]]*)\]\(([^)\s]+)(?:\s+"([^"]*)")?\)|\[([^\]]+)\]\(([^)\s]+)(?:\s+"([^"]*)")?\)|`([^`]+)`|\*\*([^*]+)\*\*|__([^_]+)__|~~([^~]+)~~|\*([^*]+)\*|_([^_]+)_)/g;
        let last_index = 0;
        let match: RegExpExecArray | null;
        let idx = 0;

        while ((match = token_re.exec(t_text)) !== null) {
            if (match.index > last_index) {
                nodes.push(t_text.slice(last_index, match.index));
            }
            const k = `${t_key_prefix}-${idx++}`;

            if (match[2] !== undefined || (match[0].startsWith("![") && match[3] !== undefined)) {
                // Image
                const alt = match[2] ?? "";
                const raw_src = match[3] ?? "";
                const title = match[4];
                const resolved_src = resolveDocImageSrc(t_source_path, raw_src);
                nodes.push(<img key={k} src={resolved_src} alt={alt} title={title} loading="lazy" />);
            } else if (match[5] !== undefined && match[6] !== undefined) {
                // Link
                const label = match[5];
                const href = match[6];
                const title = match[7];
                const is_external = /^(https?:|mailto:|tel:)/i.test(href);
                if (is_external) {
                    nodes.push(
                        <a key={k} href={href} title={title} target="_blank" rel="noopener noreferrer" className="docs-link-external">
                            <span>{renderInline(label, k)}</span>
                            <ExternalLink size={12} aria-label="(external link)" />
                        </a>,
                    );
                } else {
                    const internal = resolveInternalDocLink(t_source_path, href);
                    if (internal) {
                        nodes.push(
                            <button
                                key={k}
                                type="button"
                                title={title}
                                onClick={() => handleInternalNav(internal.articleId, internal.hash)}
                                className="docs-link-internal bg-transparent border-0 p-0 inline font-inherit"
                            >
                                {renderInline(label, k)}
                            </button>,
                        );
                    } else {
                        nodes.push(
                            <code key={k} className="docs-inline-code" title={href}>
                                {label}
                            </code>,
                        );
                    }
                }
            } else if (match[8] !== undefined) {
                nodes.push(
                    <code key={k} className="docs-inline-code">
                        {match[8]}
                    </code>,
                );
            } else if (match[9] !== undefined || match[10] !== undefined) {
                nodes.push(<strong key={k}>{renderInline(match[9] ?? match[10], k)}</strong>);
            } else if (match[11] !== undefined) {
                nodes.push(<del key={k}>{renderInline(match[11], k)}</del>);
            } else if (match[12] !== undefined || match[13] !== undefined) {
                nodes.push(<em key={k}>{renderInline(match[12] ?? match[13], k)}</em>);
            }

            last_index = token_re.lastIndex;
        }

        if (last_index < t_text.length) {
            nodes.push(t_text.slice(last_index));
        }
        return nodes;
    };

    const lines = t_content.replace(/\r\n/g, "\n").split("\n");
    const blocks: ReactNode[] = [];
    let i = 0;
    let block_key = 0;

    const isTableSeparator = (t_line: string): boolean => {
        const trimmed = t_line.trim();
        return /^\|?(\s*:?-+:?\s*\|)+\s*:?-+:?\s*\|?$/.test(trimmed) || /^\|(\s*:?-+:?\s*\|)+$/.test(trimmed);
    };

    const splitTableRow = (t_line: string): string[] => {
        let trimmed = t_line.trim();
        if (trimmed.startsWith("|")) trimmed = trimmed.slice(1);
        if (trimmed.endsWith("|")) trimmed = trimmed.slice(0, -1);
        return trimmed.split("|").map((t_c) => t_c.trim());
    };

    while (i < lines.length) {
        const line = lines[i];
        const trimmed = line.trim();

        if (!trimmed) {
            i++;
            continue;
        }

        // Fenced code block
        const fence_match = /^(`{3,}|~{3,})(.*)$/.exec(trimmed);
        if (fence_match) {
            const fence_marker = fence_match[1][0];
            const lang = fence_match[2].trim();
            const code_lines: string[] = [];
            i++;
            while (i < lines.length) {
                const cur = lines[i].trim();
                if (cur.startsWith(fence_marker.repeat(3)) && cur.replace(new RegExp(`\\${fence_marker}`, "g"), "") === "") {
                    i++;
                    break;
                }
                code_lines.push(lines[i]);
                i++;
            }
            blocks.push(<CodeBlock key={`b-${block_key++}`} language={lang} code={code_lines.join("\n")} />);
            continue;
        }

        // Horizontal rule
        if (/^([-*_])(\s*\1){2,}$/.test(trimmed)) {
            blocks.push(<hr key={`b-${block_key++}`} />);
            i++;
            continue;
        }

        // Heading
        const heading_match = /^(#{1,4})\s+(.+?)(?:\s+#+)?$/.exec(trimmed);
        if (heading_match) {
            const level = heading_match[1].length;
            const raw_text = heading_match[2].trim();
            const base = slugifyHeading(raw_text) || "section";
            const count = heading_counts.get(base) ?? 0;
            heading_counts.set(base, count + 1);
            const id = count === 0 ? base : `${base}-${count}`;
            const k = `b-${block_key++}`;
            const inner = (
                <Fragment>
                    {renderInline(raw_text, k)}
                    <a href={`#${id}`} className="docs-heading-anchor" aria-label={`Anchor for ${raw_text}`}>
                        #
                    </a>
                </Fragment>
            );
            if (level === 1)
                blocks.push(
                    <h1 key={k} id={id}>
                        {inner}
                    </h1>,
                );
            else if (level === 2)
                blocks.push(
                    <h2 key={k} id={id}>
                        {inner}
                    </h2>,
                );
            else if (level === 3)
                blocks.push(
                    <h3 key={k} id={id}>
                        {inner}
                    </h3>,
                );
            else
                blocks.push(
                    <h4 key={k} id={id}>
                        {inner}
                    </h4>,
                );
            i++;
            continue;
        }

        // Blockquote / GitHub Alert
        if (trimmed.startsWith(">")) {
            const quote_lines: string[] = [];
            while (i < lines.length && lines[i].trim().startsWith(">")) {
                quote_lines.push(lines[i].trim().replace(/^>\s?/, ""));
                i++;
            }
            const alert_match = /^\[!(NOTE|TIP|IMPORTANT|WARNING|CAUTION)\]\s*$/i.exec(quote_lines[0] ?? "");
            const k = `b-${block_key++}`;
            if (alert_match) {
                const kind = alert_match[1].toLowerCase();
                const body_text = quote_lines.slice(1).join("\n");
                blocks.push(
                    <div key={k} className={`docs-alert docs-alert-${kind}`}>
                        <div className="docs-alert-title">{alert_match[1].toUpperCase()}</div>
                        <div>{renderInline(body_text, k)}</div>
                    </div>,
                );
            } else {
                blocks.push(<blockquote key={k}>{renderInline(quote_lines.join(" "), k)}</blockquote>);
            }
            continue;
        }

        // Table
        if (i + 1 < lines.length && trimmed.includes("|") && isTableSeparator(lines[i + 1])) {
            const headers = splitTableRow(lines[i]);
            i += 2;
            const rows: string[][] = [];
            while (i < lines.length && lines[i].trim().includes("|") && lines[i].trim() !== "") {
                rows.push(splitTableRow(lines[i]));
                i++;
            }
            const k = `b-${block_key++}`;
            blocks.push(
                <div key={k} className="docs-table-wrap">
                    <table>
                        <thead>
                            <tr>
                                {headers.map((t_h, t_hi) => (
                                    <th key={`${k}-h-${t_hi}`}>{renderInline(t_h, `${k}-h-${t_hi}`)}</th>
                                ))}
                            </tr>
                        </thead>
                        <tbody>
                            {rows.map((t_row, t_ri) => (
                                <tr key={`${k}-r-${t_ri}`}>
                                    {headers.map((_, t_ci) => (
                                        <td key={`${k}-r-${t_ri}-c-${t_ci}`}>
                                            {renderInline(t_row[t_ci] ?? "", `${k}-r-${t_ri}-c-${t_ci}`)}
                                        </td>
                                    ))}
                                </tr>
                            ))}
                        </tbody>
                    </table>
                </div>,
            );
            continue;
        }

        // Unordered / Ordered list
        if (/^([-*+]|\d+\.)\s+/.test(trimmed)) {
            const is_ordered = /^\d+\.\s+/.test(trimmed);
            const items: { text: string; checked?: boolean }[] = [];
            while (i < lines.length) {
                const cur = lines[i].trim();
                const ul_match = /^[-*+]\s+(.*)$/.exec(cur);
                const ol_match = /^\d+\.\s+(.*)$/.exec(cur);
                if (is_ordered && ol_match) {
                    items.push({ text: ol_match[1] });
                    i++;
                } else if (!is_ordered && ul_match) {
                    const task_match = /^\[( |x|X)\]\s+(.*)$/.exec(ul_match[1]);
                    if (task_match) {
                        items.push({ text: task_match[2], checked: task_match[1].toLowerCase() === "x" });
                    } else {
                        items.push({ text: ul_match[1] });
                    }
                    i++;
                } else {
                    break;
                }
            }
            const k = `b-${block_key++}`;
            const ListTag = is_ordered ? "ol" : "ul";
            blocks.push(
                <ListTag key={k}>
                    {items.map((t_item, t_li) =>
                        t_item.checked !== undefined ? (
                            <li key={`${k}-li-${t_li}`} className="docs-task-item">
                                <input type="checkbox" checked={t_item.checked} readOnly aria-label={t_item.text} />
                                <span>{renderInline(t_item.text, `${k}-li-${t_li}`)}</span>
                            </li>
                        ) : (
                            <li key={`${k}-li-${t_li}`}>{renderInline(t_item.text, `${k}-li-${t_li}`)}</li>
                        ),
                    )}
                </ListTag>,
            );
            continue;
        }

        // Paragraph
        const para_lines: string[] = [];
        while (i < lines.length) {
            const cur = lines[i];
            const cur_trim = cur.trim();
            if (
                !cur_trim ||
                /^(#{1,4})\s+/.test(cur_trim) ||
                /^(`{3,}|~{3,})/.test(cur_trim) ||
                cur_trim.startsWith(">") ||
                /^([-*+]|\d+\.)\s+/.test(cur_trim) ||
                /^([-*_])(\s*\1){2,}$/.test(cur_trim)
            ) {
                break;
            }
            if (i + 1 < lines.length && cur_trim.includes("|") && isTableSeparator(lines[i + 1])) {
                break;
            }
            para_lines.push(cur_trim);
            i++;
        }
        const k = `b-${block_key++}`;
        blocks.push(<p key={k}>{renderInline(para_lines.join(" "), k)}</p>);
    }

    return <div className="docs-markdown">{blocks}</div>;
}
