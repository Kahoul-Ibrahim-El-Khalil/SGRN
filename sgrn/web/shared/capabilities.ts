export type PlatformCapabilities = {
  prompting: {
    enabled: boolean;
    service?: { state?: string; sub_state?: string };
  };
  semantic: {
    enabled: boolean;
    timer?: { state?: string; sub_state?: string };
    worker?: { state?: string; result?: string };
  };
};

/**
 * Fetch platform service capabilities once. Returns null on network/auth
 * errors so callers can degrade gracefully without throwing.
 *
 * Kept framework-free (no `react` import) so `sgrn/web/shared/` compiles
 * cleanly from every dashboard's tsconfig.
 */
export async function fetchCapabilities(
  t_token: string,
  t_signal?: AbortSignal,
): Promise<PlatformCapabilities | null> {
  if (!t_token) return null;
  try {
    const response = await fetch("/sgrn/api/v1/capabilities", {
      headers: { Authorization: `Bearer ${t_token}` },
      signal: t_signal,
    });
    if (!response.ok) return null;
    return (await response.json()) as PlatformCapabilities;
  } catch {
    return null;
  }
}
