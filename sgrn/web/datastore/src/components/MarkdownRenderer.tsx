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

function slugifyHeading(text: string): string {
    let cleaned = text.toLowerCase().replace(/`([^`]*)`/g, "$1");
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

function CodeBlock({ language, code }: { language: string; code: string }) {
    const [copied, setCopied] = useState(false);

    const handleCopy = async () => {
        try {
            await navigator.clipboard.writeText(code);
            setCopied(true);
            setTimeout(() => setCopied(false), 1800);
        } catch {
            // Clipboard may be unavailable in restricted contexts
        }
    };

    const lang = language.toLowerCase() || "plaintext";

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
                {code}
            </SyntaxHighlighter>
        </div>
    );
}

export function MarkdownRenderer({ content, sourcePath, onNavigateInternal }: MarkdownRendererProps) {
    const navigate = useNavigate();
    const headingCounts = new Map<string, number>();

    const handleInternalNav = (articleId: string, hash?: string) => {
        if (onNavigateInternal) {
            onNavigateInternal(articleId, hash);
            return;
        }
        const targetUrl = `/docs/${articleId}${hash ? `#${hash}` : ""}`;
        navigate(targetUrl);
    };

    const renderInline = (text: string, keyPrefix: string): ReactNode[] => {
        const nodes: ReactNode[] = [];
        // Match images, links, inline code, bold, italic, strikethrough
        const tokenRe =
            /(!\[([^\]]*)\]\(([^)\s]+)(?:\s+"([^"]*)")?\)|\[([^\]]+)\]\(([^)\s]+)(?:\s+"([^"]*)")?\)|`([^`]+)`|\*\*([^*]+)\*\*|__([^_]+)__|~~([^~]+)~~|\*([^*]+)\*|_([^_]+)_)/g;
        let lastIndex = 0;
        let match: RegExpExecArray | null;
        let idx = 0;

        while ((match = tokenRe.exec(text)) !== null) {
            if (match.index > lastIndex) {
                nodes.push(text.slice(lastIndex, match.index));
            }
            const k = `${keyPrefix}-${idx++}`;

            if (match[2] !== undefined || (match[0].startsWith("![") && match[3] !== undefined)) {
                // Image
                const alt = match[2] ?? "";
                const rawSrc = match[3] ?? "";
                const title = match[4];
                const resolvedSrc = resolveDocImageSrc(sourcePath, rawSrc);
                nodes.push(<img key={k} src={resolvedSrc} alt={alt} title={title} loading="lazy" />);
            } else if (match[5] !== undefined && match[6] !== undefined) {
                // Link
                const label = match[5];
                const href = match[6];
                const title = match[7];
                const isExternal = /^(https?:|mailto:|tel:)/i.test(href);
                if (isExternal) {
                    nodes.push(
                        <a key={k} href={href} title={title} target="_blank" rel="noopener noreferrer" className="docs-link-external">
                            <span>{renderInline(label, k)}</span>
                            <ExternalLink size={12} aria-label="(external link)" />
                        </a>,
                    );
                } else {
                    const internal = resolveInternalDocLink(sourcePath, href);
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

            lastIndex = tokenRe.lastIndex;
        }

        if (lastIndex < text.length) {
            nodes.push(text.slice(lastIndex));
        }
        return nodes;
    };

    const lines = content.replace(/\r\n/g, "\n").split("\n");
    const blocks: ReactNode[] = [];
    let i = 0;
    let blockKey = 0;

    const isTableSeparator = (line: string): boolean => {
        const trimmed = line.trim();
        return /^\|?(\s*:?-+:?\s*\|)+\s*:?-+:?\s*\|?$/.test(trimmed) || /^\|(\s*:?-+:?\s*\|)+$/.test(trimmed);
    };

    const splitTableRow = (line: string): string[] => {
        let trimmed = line.trim();
        if (trimmed.startsWith("|")) trimmed = trimmed.slice(1);
        if (trimmed.endsWith("|")) trimmed = trimmed.slice(0, -1);
        return trimmed.split("|").map((c) => c.trim());
    };

    while (i < lines.length) {
        const line = lines[i];
        const trimmed = line.trim();

        if (!trimmed) {
            i++;
            continue;
        }

        // Fenced code block
        const fenceMatch = /^(`{3,}|~{3,})(.*)$/.exec(trimmed);
        if (fenceMatch) {
            const fenceMarker = fenceMatch[1][0];
            const lang = fenceMatch[2].trim();
            const codeLines: string[] = [];
            i++;
            while (i < lines.length) {
                const cur = lines[i].trim();
                if (cur.startsWith(fenceMarker.repeat(3)) && cur.replace(new RegExp(`\\${fenceMarker}`, "g"), "") === "") {
                    i++;
                    break;
                }
                codeLines.push(lines[i]);
                i++;
            }
            blocks.push(<CodeBlock key={`b-${blockKey++}`} language={lang} code={codeLines.join("\n")} />);
            continue;
        }

        // Horizontal rule
        if (/^([-*_])(\s*\1){2,}$/.test(trimmed)) {
            blocks.push(<hr key={`b-${blockKey++}`} />);
            i++;
            continue;
        }

        // Heading
        const headingMatch = /^(#{1,4})\s+(.+?)(?:\s+#+)?$/.exec(trimmed);
        if (headingMatch) {
            const level = headingMatch[1].length;
            const rawText = headingMatch[2].trim();
            const base = slugifyHeading(rawText) || "section";
            const count = headingCounts.get(base) ?? 0;
            headingCounts.set(base, count + 1);
            const id = count === 0 ? base : `${base}-${count}`;
            const k = `b-${blockKey++}`;
            const inner = (
                <Fragment>
                    {renderInline(rawText, k)}
                    <a href={`#${id}`} className="docs-heading-anchor" aria-label={`Anchor for ${rawText}`}>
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
            const quoteLines: string[] = [];
            while (i < lines.length && lines[i].trim().startsWith(">")) {
                quoteLines.push(lines[i].trim().replace(/^>\s?/, ""));
                i++;
            }
            const alertMatch = /^\[!(NOTE|TIP|IMPORTANT|WARNING|CAUTION)\]\s*$/i.exec(quoteLines[0] ?? "");
            const k = `b-${blockKey++}`;
            if (alertMatch) {
                const kind = alertMatch[1].toLowerCase();
                const bodyText = quoteLines.slice(1).join("\n");
                blocks.push(
                    <div key={k} className={`docs-alert docs-alert-${kind}`}>
                        <div className="docs-alert-title">{alertMatch[1].toUpperCase()}</div>
                        <div>{renderInline(bodyText, k)}</div>
                    </div>,
                );
            } else {
                blocks.push(<blockquote key={k}>{renderInline(quoteLines.join(" "), k)}</blockquote>);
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
            const k = `b-${blockKey++}`;
            blocks.push(
                <div key={k} className="docs-table-wrap">
                    <table>
                        <thead>
                            <tr>
                                {headers.map((h, hi) => (
                                    <th key={`${k}-h-${hi}`}>{renderInline(h, `${k}-h-${hi}`)}</th>
                                ))}
                            </tr>
                        </thead>
                        <tbody>
                            {rows.map((row, ri) => (
                                <tr key={`${k}-r-${ri}`}>
                                    {headers.map((_, ci) => (
                                        <td key={`${k}-r-${ri}-c-${ci}`}>{renderInline(row[ci] ?? "", `${k}-r-${ri}-c-${ci}`)}</td>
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
            const isOrdered = /^\d+\.\s+/.test(trimmed);
            const items: { text: string; checked?: boolean }[] = [];
            while (i < lines.length) {
                const cur = lines[i].trim();
                const ulMatch = /^[-*+]\s+(.*)$/.exec(cur);
                const olMatch = /^\d+\.\s+(.*)$/.exec(cur);
                if (isOrdered && olMatch) {
                    items.push({ text: olMatch[1] });
                    i++;
                } else if (!isOrdered && ulMatch) {
                    const taskMatch = /^\[( |x|X)\]\s+(.*)$/.exec(ulMatch[1]);
                    if (taskMatch) {
                        items.push({ text: taskMatch[2], checked: taskMatch[1].toLowerCase() === "x" });
                    } else {
                        items.push({ text: ulMatch[1] });
                    }
                    i++;
                } else {
                    break;
                }
            }
            const k = `b-${blockKey++}`;
            const ListTag = isOrdered ? "ol" : "ul";
            blocks.push(
                <ListTag key={k}>
                    {items.map((item, li) =>
                        item.checked !== undefined ? (
                            <li key={`${k}-li-${li}`} className="docs-task-item">
                                <input type="checkbox" checked={item.checked} readOnly aria-label={item.text} />
                                <span>{renderInline(item.text, `${k}-li-${li}`)}</span>
                            </li>
                        ) : (
                            <li key={`${k}-li-${li}`}>{renderInline(item.text, `${k}-li-${li}`)}</li>
                        ),
                    )}
                </ListTag>,
            );
            continue;
        }

        // Paragraph
        const paraLines: string[] = [];
        while (i < lines.length) {
            const cur = lines[i];
            const curTrim = cur.trim();
            if (
                !curTrim ||
                /^(#{1,4})\s+/.test(curTrim) ||
                /^(`{3,}|~{3,})/.test(curTrim) ||
                curTrim.startsWith(">") ||
                /^([-*+]|\d+\.)\s+/.test(curTrim) ||
                /^([-*_])(\s*\1){2,}$/.test(curTrim)
            ) {
                break;
            }
            if (i + 1 < lines.length && curTrim.includes("|") && isTableSeparator(lines[i + 1])) {
                break;
            }
            paraLines.push(curTrim);
            i++;
        }
        const k = `b-${blockKey++}`;
        blocks.push(<p key={k}>{renderInline(paraLines.join(" "), k)}</p>);
    }

    return <div className="docs-markdown">{blocks}</div>;
}
