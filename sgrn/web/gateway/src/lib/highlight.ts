export type HighlightLanguage = "json" | "scl" | "policy";

function escapeHtml(text: string): string {
  return text
    .replaceAll("&", "&amp;")
    .replaceAll("<", "&lt;")
    .replaceAll(">", "&gt;");
}

const SCL_KEYWORDS = new Set([
  "DATA_BLOCK",
  "END_DATA_BLOCK",
  "TYPE",
  "END_TYPE",
  "STRUCT",
  "END_STRUCT",
  "VAR",
  "VAR_INPUT",
  "VAR_OUTPUT",
  "VAR_IN_OUT",
  "VAR_GLOBAL",
  "END_VAR",
  "BEGIN",
  "ARRAY",
  "OF",
  "TITLE",
  "VERSION",
  "ATTRIBUTE",
  "AT",
  "TRUE",
  "FALSE",
]);

const SCL_TYPES = new Set([
  "BOOL",
  "BYTE",
  "WORD",
  "DWORD",
  "LWORD",
  "SINT",
  "USINT",
  "INT",
  "UINT",
  "DINT",
  "UDINT",
  "LINT",
  "ULINT",
  "REAL",
  "LREAL",
  "STRING",
  "WSTRING",
  "CHAR",
  "TIME",
  "DATE",
  "TOD",
  "DT",
  "DTL",
]);

const AS_KEYWORDS = new Set([
  "void",
  "bool",
  "int",
  "int8",
  "int16",
  "int32",
  "int64",
  "uint",
  "uint8",
  "uint16",
  "uint32",
  "uint64",
  "float",
  "double",
  "string",
  "const",
  "if",
  "else",
  "for",
  "while",
  "do",
  "switch",
  "case",
  "default",
  "break",
  "continue",
  "return",
  "true",
  "false",
  "null",
  "class",
  "struct",
  "enum",
  "namespace",
  "in",
  "out",
  "inout",
  "auto",
]);

function highlightJson(code: string): string {
  const escaped = escapeHtml(code);
  return escaped.replace(
    /("(?:\\.|[^"\\])*")(\s*:)?|\b(true|false|null)\b|-?\d+(?:\.\d+)?(?:[eE][+-]?\d+)?/g,
    (match, str?: string, colon?: string, kw?: string) => {
      if (str !== undefined) {
        if (colon) {
          return `<span class="tok-key">${str}</span>${colon}`;
        }
        return `<span class="tok-str">${str}</span>`;
      }
      if (kw !== undefined) {
        return `<span class="tok-kw">${kw}</span>`;
      }
      return `<span class="tok-num">${match}</span>`;
    },
  );
}

function highlightScl(code: string): string {
  const escaped = escapeHtml(code);
  return escaped.replace(
    /(\/\/[^\n]*|\(\*[\s\S]*?\*\)|'(?:\\.|[^'\\])*'|"(?:\\.|[^"\\])*"|\b[A-Za-z_][A-Za-z0-9_]*\b|\b\d+(?:\.\d+)?\b)/g,
    (match) => {
      if (match.startsWith("//") || match.startsWith("(*")) {
        return `<span class="tok-com">${match}</span>`;
      }
      if (match.startsWith("'") || match.startsWith('"')) {
        return `<span class="tok-str">${match}</span>`;
      }
      if (/^\d/.test(match)) {
        return `<span class="tok-num">${match}</span>`;
      }
      const upper = match.toUpperCase();
      if (SCL_KEYWORDS.has(upper)) {
        return `<span class="tok-kw">${match}</span>`;
      }
      if (SCL_TYPES.has(upper)) {
        return `<span class="tok-type">${match}</span>`;
      }
      return match;
    },
  );
}

function highlightPolicy(code: string): string {
  const escaped = escapeHtml(code);
  return escaped.replace(
    /(\/\/[^\n]*|\/\*[\s\S]*?\*\/|"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'|\b[A-Za-z_][A-Za-z0-9_]*\b(?=\s*\()|\b[A-Za-z_][A-Za-z0-9_]*\b|\b\d+(?:\.\d+)?\b)/g,
    (match, _group, offset: number, full: string) => {
      if (match.startsWith("//") || match.startsWith("/*")) {
        return `<span class="tok-com">${match}</span>`;
      }
      if (match.startsWith('"') || match.startsWith("'")) {
        return `<span class="tok-str">${match}</span>`;
      }
      if (/^\d/.test(match)) {
        return `<span class="tok-num">${match}</span>`;
      }
      if (AS_KEYWORDS.has(match)) {
        return `<span class="tok-kw">${match}</span>`;
      }
      const after = full.slice(offset + match.length);
      if (/^\s*\(/.test(after)) {
        return `<span class="tok-fn">${match}</span>`;
      }
      return match;
    },
  );
}

export function highlightCode(code: string, lang: HighlightLanguage): string {
  if (!code) return "";
  if (lang === "json") return highlightJson(code);
  if (lang === "scl") return highlightScl(code);
  return highlightPolicy(code);
}
