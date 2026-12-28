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
import { Terminal } from "lucide-react";

function useSignIn(
    formData: ReturnType<typeof useAuthForm>["formData"],
    login: ReturnType<typeof useAuth>["login"],
    showEvent: ReturnType<typeof useEvent>["showEvent"],
    navigate: ReturnType<typeof useNavigate>,
) {
    const [loading, setLoading] = useState(false);

    const handleSubmit = async (e: React.FormEvent) => {
        e.preventDefault();
        if (!formData.email || !formData.password) return showEvent("warning", "Please fill all fields");

        setLoading(true);
        try {
            const result = await doSignIn(formData);
            if (!handleSgrnResult(result)) return;
            const { user, token } = result.data;
            login(user, token);
            showEvent("success", "Sign in successful!");
            // Organisation/platform admins land in the dashboard; domain
            // admins (level 1) only manage storage, so they go to /drive.
            const admin_level = user.is_platform_admin === true ? 3 : (user.admin_level ?? 0);
            navigate(admin_level >= 2 ? "/admin" : "/drive", { replace: true });
        } catch {
            showEvent("error", "Network error during sign in");
        } finally {
            setLoading(false);
        }
    };

    return { loading, handleSubmit };
}

export default function SignInPage() {
    const navigate = useNavigate();
    const { showEvent } = useEvent();
    const { login } = useAuth();
    const { formData, handleChange } = useAuthForm();
    const { timeStr, dateStr } = useClock();
    const { loading, handleSubmit } = useSignIn(formData, login, showEvent, navigate);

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
                        Access Datastore, Platform, and Prompt with one account.
                    </p>

                    <form onSubmit={handleSubmit} className="signin-form">
                        <div className="signin-field">
                            <label className="signin-label" htmlFor="signin-email">Email address</label>
                            <input
                                id="signin-email"
                                className="input-desktop"
                                type="email"
                                name="email"
                                autoComplete="username"
                                value={formData.email}
                                onChange={handleChange}
                                placeholder="operator@domain.com"
                                disabled={loading}
                                required
                            />
                        </div>
                        <div className="signin-field">
                            <label className="signin-label" htmlFor="signin-password">Password</label>
                            <input
                                id="signin-password"
                                className="input-desktop"
                                type="password"
                                name="password"
                                autoComplete="current-password"
                                value={formData.password}
                                onChange={handleChange}
                                placeholder="••••••••••••"
                                disabled={loading}
                                required
                            />
                        </div>
                        <button type="submit" className="btn-desktop-primary signin-submit" disabled={loading}>
                            {loading ? "Signing in…" : "Sign in"}
                        </button>
                    </form>
                </div>

                <div className="signin-statusbar">
                    <span className="signin-clock-indicator">
                        <Terminal size={11} />
                        <span>SYSTEM ONLINE</span>
                    </span>
                    <span className="signin-statusbar-time">
                        {timeStr} · {dateStr}
                    </span>
                </div>
            </div>
        </div>
    );
}
