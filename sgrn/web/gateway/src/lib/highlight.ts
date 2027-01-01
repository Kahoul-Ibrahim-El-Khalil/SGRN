export type HighlightLanguage = "json" | "scl" | "policy";

function escapeHtml(t_text: string): string {
  return t_text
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

function highlightJson(t_code: string): string {
  const escaped = escapeHtml(t_code);
  return escaped.replace(
    /("(?:\\.|[^"\\])*")(\s*:)?|\b(true|false|null)\b|-?\d+(?:\.\d+)?(?:[eE][+-]?\d+)?/g,
    (t_match, t_str?: string, t_colon?: string, t_kw?: string) => {
      if (t_str !== undefined) {
        if (t_colon) {
          return `<span class="tok-key">${t_str}</span>${t_colon}`;
        }
        return `<span class="tok-str">${t_str}</span>`;
      }
      if (t_kw !== undefined) {
        return `<span class="tok-kw">${t_kw}</span>`;
      }
      return `<span class="tok-num">${t_match}</span>`;
    },
  );
}

function highlightScl(t_code: string): string {
  const escaped = escapeHtml(t_code);
  return escaped.replace(
    /(\/\/[^\n]*|\(\*[\s\S]*?\*\)|'(?:\\.|[^'\\])*'|"(?:\\.|[^"\\])*"|\b[A-Za-z_][A-Za-z0-9_]*\b|\b\d+(?:\.\d+)?\b)/g,
    (t_match) => {
      if (t_match.startsWith("//") || t_match.startsWith("(*")) {
        return `<span class="tok-com">${t_match}</span>`;
      }
      if (t_match.startsWith("'") || t_match.startsWith('"')) {
        return `<span class="tok-str">${t_match}</span>`;
      }
      if (/^\d/.test(t_match)) {
        return `<span class="tok-num">${t_match}</span>`;
      }
      const upper = t_match.toUpperCase();
      if (SCL_KEYWORDS.has(upper)) {
        return `<span class="tok-kw">${t_match}</span>`;
      }
      if (SCL_TYPES.has(upper)) {
        return `<span class="tok-type">${t_match}</span>`;
      }
      return t_match;
    },
  );
}

function highlightPolicy(t_code: string): string {
  const escaped = escapeHtml(t_code);
  return escaped.replace(
    /(\/\/[^\n]*|\/\*[\s\S]*?\*\/|"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'|\b[A-Za-z_][A-Za-z0-9_]*\b(?=\s*\()|\b[A-Za-z_][A-Za-z0-9_]*\b|\b\d+(?:\.\d+)?\b)/g,
    (t_match, _group, t_offset: number, t_full: string) => {
      if (t_match.startsWith("//") || t_match.startsWith("/*")) {
        return `<span class="tok-com">${t_match}</span>`;
      }
      if (t_match.startsWith('"') || t_match.startsWith("'")) {
        return `<span class="tok-str">${t_match}</span>`;
      }
      if (/^\d/.test(t_match)) {
        return `<span class="tok-num">${t_match}</span>`;
      }
      if (AS_KEYWORDS.has(t_match)) {
        return `<span class="tok-kw">${t_match}</span>`;
      }
      const after = t_full.slice(t_offset + t_match.length);
      if (/^\s*\(/.test(after)) {
        return `<span class="tok-fn">${t_match}</span>`;
      }
      return t_match;
    },
  );
}

export function highlightCode(
  t_code: string,
  t_lang: HighlightLanguage,
): string {
  if (!t_code) return "";
  if (t_lang === "json") return highlightJson(t_code);
  if (t_lang === "scl") return highlightScl(t_code);
  return highlightPolicy(t_code);
}
