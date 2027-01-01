// Single place that persists/forgets a session cookie. Kept local so the
// datastore dashboard builds and deploys without the platform's shared/ dir.
export function saveSessionCookie(t_token: string): void {
    const secure = window.location.protocol === "https:" ? "; Secure" : "";
    document.cookie = `SGRN_SESSION=${encodeURIComponent(t_token)}; Path=/; SameSite=Strict${secure}`;
}

export function clearSession(): void {
    for (const store of [sessionStorage, localStorage]) {
        store.removeItem("SGRN-TOKEN");
        store.removeItem("user_info");
    }
    // Shared with Platform and Prompt; left behind, it silently signs the user back in.
    document.cookie = "SGRN_SESSION=; Path=/; Max-Age=0; Secure; SameSite=Strict";
}
