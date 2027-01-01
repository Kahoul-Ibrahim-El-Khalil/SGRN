function normalizeBasePath(t_base_path: string): string {
  if (!t_base_path || t_base_path === "/") {
    return "";
  }
  return t_base_path.endsWith("/") ? t_base_path.slice(0, -1) : t_base_path;
}

let base_path_override: string | null = null;

export function setBasePath(t_base_path: string | null): void {
  base_path_override =
    t_base_path === null ? null : normalizeBasePath(t_base_path);
}

export function getBasePath(): string {
  if (base_path_override !== null) {
    return base_path_override;
  }

  if (typeof window !== "undefined") {
    const win = window as Window & { __SGRN_BASE__?: string };
    if (typeof win.__SGRN_BASE__ === "string") {
      return normalizeBasePath(win.__SGRN_BASE__);
    }

    const base_href = document.querySelector("base")?.getAttribute("href");
    if (base_href) {
      return normalizeBasePath(base_href);
    }
  }

  return "";
}

export function api(t_path: string): string {
  return `${getBasePath()}${t_path}`;
}

export function ws(t_path: string): string {
  const location_like =
    typeof window !== "undefined" ? window.location : globalThis.location;
  const scheme = location_like?.protocol === "https:" ? "wss" : "ws";
  if (typeof window !== "undefined") {
    const win = window as Window & {
      __SGRN_WS_PORT__?: number;
      __SGRN_BASE__?: string;
    };
    if (win.__SGRN_WS_PORT__) {
      const hostname = location_like?.hostname ?? "localhost";
      const token =
        sessionStorage.getItem("SGRN-TOKEN") ||
        localStorage.getItem("SGRN-TOKEN");
      const separator = t_path.includes("?") ? "&" : "?";
      const auth_query = token
        ? `${separator}token=${encodeURIComponent(token)}`
        : "";
      return `${scheme}://${hostname}:${win.__SGRN_WS_PORT__}${t_path}${auth_query}`;
    }
  }
  const host = location_like?.host ?? "localhost";
  const token =
    typeof window !== "undefined"
      ? sessionStorage.getItem("SGRN-TOKEN") ||
        localStorage.getItem("SGRN-TOKEN")
      : null;
  const separator = t_path.includes("?") ? "&" : "?";
  const auth_query = token
    ? `${separator}token=${encodeURIComponent(token)}`
    : "";
  return `${scheme}://${host}${getBasePath()}${t_path}${auth_query}`;
}
