// @/pages/drive/pathDisplay.ts
//
// Presentation transform for domain namespaces. Storage paths are always
// canonical ("/domains/<name>/..."), only UI rendering maps them to "@<name>/..."
// so a domain reads like a real handle ("@acme") instead of "domains/".

export const DOMAIN_PATH_PREFIX = "/domains/";

export function toDisplayDrivePath(t_p: string | null | undefined): string {
    if (!t_p) return "";
    return t_p.startsWith(DOMAIN_PATH_PREFIX) ? "@" + t_p.slice(DOMAIN_PATH_PREFIX.length) : t_p;
}

/** Extracts the domain segment of a canonical path, "" if not domain-scoped. */
export function domainOfPath(t_p: string | null | undefined): string {
    if (!t_p || !t_p.startsWith(DOMAIN_PATH_PREFIX)) return "";
    const rest = t_p.slice(DOMAIN_PATH_PREFIX.length);
    return rest.slice(0, Math.max(0, rest.indexOf("/")));
}

/** "@acme" when the path lives inside the /domains/<name> namespace, else null. */
export function domainDisplaySegment(t_p: string | null | undefined): { name: string; path: string } | null {
    const domain = domainOfPath(t_p);
    return domain ? { name: "@" + domain, path: DOMAIN_PATH_PREFIX + domain } : null;
}
