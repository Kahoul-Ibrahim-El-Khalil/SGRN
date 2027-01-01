// @/pages/signin/page.tsx
import { useState } from "react";
import { useNavigate } from "react-router-dom";
import { useAuth } from "@/contexts/AuthContext";
import { useEvent } from "@/contexts/EventContext";
import { doSignIn } from "@/pages/signin/backend";
import { useAuthForm } from "@/pages/signin/hooks/useAuthForm";
import { useClock } from "@/pages/signin/hooks/useClock";
import { handleSgrnResult } from "@/backend/errorHandler";
import ThemeToggle from "@/components/ThemeToggle";
import { isPlatformMounted } from "@/lib/appPath";
import { Terminal } from "lucide-react";

function useSignIn(
    t_form_data: ReturnType<typeof useAuthForm>["formData"],
    t_login: ReturnType<typeof useAuth>["login"],
    t_show_event: ReturnType<typeof useEvent>["showEvent"],
    t_navigate: ReturnType<typeof useNavigate>,
) {
    const [loading, setLoading] = useState(false);
    const [error, setError] = useState<string | null>(null);

    const handleSubmit = async (t_e: React.FormEvent) => {
        t_e.preventDefault();
        if (!t_form_data.email || !t_form_data.password) {
            setError("Please fill all fields");
            return t_show_event("warning", "Please fill all fields");
        }

        setLoading(true);
        setError(null);
        try {
            const result = await doSignIn(t_form_data);
            if (!handleSgrnResult(result)) {
                const err = (result as { error?: { message?: string } | string }).error;
                setError(typeof err === "string" ? err : err?.message || "Unable to sign in");
                return;
            }
            const { user, token } = result.data;
            t_login(user, token);
            t_show_event("success", "Sign in successful!");
            // Organisation/platform admins land in the dashboard; domain
            // admins (level 1) only manage storage, so they go to /drive.
            const admin_level = user.is_platform_admin === true ? 3 : (user.admin_level ?? 0);
            t_navigate(admin_level >= 2 ? "/admin" : "/drive", { replace: true });
        } catch {
            setError("Network error during sign in");
            t_show_event("error", "Network error during sign in");
        } finally {
            setLoading(false);
        }
    };

    return { loading, error, handleSubmit };
}

export default function SignInPage() {
    const navigate = useNavigate();
    const { showEvent: show_event } = useEvent();
    const { login } = useAuth();
    const { formData: form_data, handleChange: handle_change } = useAuthForm();
    const { timeStr: time_str, dateStr: date_str } = useClock();
    const { loading, error, handleSubmit: handle_submit } = useSignIn(form_data, login, show_event, navigate);

    return (
        <div className="signin-root">
            <div className="signin-window">
                <div className="signin-titlebar">
                    <span className="signin-titlebar-label">
                        <span className="signin-brand-mark">S</span>
                        SGRN — Operator Sign In
                    </span>
                    <ThemeToggle />
                </div>

                <div className="signin-window-body">
                    <h1 className="signin-form-title">Sign in</h1>
                    <p className="signin-brand-desc">
                        {isPlatformMounted()
                            ? "Access Datastore, Platform, and Prompt with one account."
                            : "Access your files and administration tools."}
                    </p>

                    <form onSubmit={handle_submit} className="signin-form">
                        <div className="signin-field">
                            <label className="signin-label" htmlFor="signin-email">
                                Email address
                            </label>
                            <input
                                id="signin-email"
                                className="input-desktop"
                                type="email"
                                name="email"
                                autoComplete="username"
                                value={form_data.email}
                                onChange={handle_change}
                                placeholder="operator@domain.com"
                                disabled={loading}
                                required
                            />
                        </div>
                        <div className="signin-field">
                            <label className="signin-label" htmlFor="signin-password">
                                Password
                            </label>
                            <input
                                id="signin-password"
                                className="input-desktop"
                                type="password"
                                name="password"
                                autoComplete="current-password"
                                value={form_data.password}
                                onChange={handle_change}
                                placeholder="••••••••••••"
                                disabled={loading}
                                required
                            />
                        </div>
                        {error && (
                            <p className="signin-error" role="alert">
                                {error}
                            </p>
                        )}
                        <button type="submit" className="btn-desktop-primary signin-submit" disabled={loading}>
                            {loading ? "Signing in…" : "Sign in"}
                        </button>
                    </form>
                    <small className="signin-note">
                        Authentication is provided by the SGRN datastore.
                        {isPlatformMounted() ? " Your session is shared with the other dashboards." : ""}
                    </small>
                </div>

                <div className="signin-statusbar">
                    <span className="signin-clock-indicator">
                        <Terminal size={11} />
                        <span>SYSTEM ONLINE</span>
                    </span>
                    <span className="signin-statusbar-time">
                        {time_str} · {date_str}
                    </span>
                </div>
            </div>
        </div>
    );
}
