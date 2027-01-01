// Shared session token helper for SGRN web apps (Platform & Prompt).
// Keeps sessionStorage, localStorage, and the SGRN_SESSION cookie in sync.

export const TOKEN_KEY = "SGRN-TOKEN";
export const USER_KEY = "user_info";

export function readStoredToken(): string {
  return (
    sessionStorage.getItem(TOKEN_KEY) ?? localStorage.getItem(TOKEN_KEY) ?? ""
  );
}

export function saveStoredToken(t_token: string, t_user?: unknown): void {
  sessionStorage.setItem(TOKEN_KEY, t_token);
  localStorage.setItem(TOKEN_KEY, t_token);
  document.cookie = `SGRN_SESSION=${encodeURIComponent(t_token)}; Path=/; Secure; SameSite=Strict`;
  if (t_user !== undefined) {
    const serialized = JSON.stringify(t_user);
    sessionStorage.setItem(USER_KEY, serialized);
    localStorage.setItem(USER_KEY, serialized);
  }
}

export function clearStoredToken(): void {
  sessionStorage.removeItem(TOKEN_KEY);
  localStorage.removeItem(TOKEN_KEY);
  sessionStorage.removeItem(USER_KEY);
  localStorage.removeItem(USER_KEY);
  document.cookie = "SGRN_SESSION=; Path=/; Max-Age=0; Secure; SameSite=Strict";
}
