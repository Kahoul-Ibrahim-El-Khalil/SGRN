import { CommandPalette } from "@/components/CommandPalette";
// @/components/TopBar.tsx
// Combined desktop top bar: horizontally merges the navigation links
// (previously the sidebar) with the header actions (previously the top bar).
// It is collapsed by default (a thin strip at the top edge) and slides open
// on hover — see .desktop-topbar-zone in layers/shell.css.
import { useNavigate, useLocation } from "react-router-dom";
import { Home, LayoutDashboard, LogOut } from "lucide-react";
import { useAuth } from "@/contexts/AuthContext";
import { APP_NAV_ITEMS } from "@/config/navigation";
import { handleSignOut } from "@/pages/signin/backend";
import { isPlatformMounted } from "@/lib/appPath";
import ThemeToggle from "@/components/ThemeToggle";

export const TopBar = () => {
    const navigate = useNavigate();
    const location = useLocation();
    const { user, logout } = useAuth();

    // Same rule as ProtectedRoute, so nav never shows a page that would redirect.
    const is_admin = user?.is_platform_admin === true || (user?.admin_level ?? 0) >= 2;
    const visible_items = APP_NAV_ITEMS.filter((t_item) => !t_item.adminOnly || is_admin);

    const handleSignOutClick = async () => {
        try {
            await handleSignOut();
        } catch (error) {
            console.error("Server sign-out failed:", error);
        } finally {
            // Also resets the in-memory user, then redirects to sign-in.
            logout();
        }
    };

    return (
        <header className="desktop-topbar-zone">
            <div className="desktop-topbar">
                <nav className="topbar-nav" aria-label="Main navigation">
                    <div className="topbar-logo-area">
                        <LayoutDashboard className="sidebar-logo-icon" size={16} />
                    </div>
                    {visible_items.map((t_item) => {
                        const Icon = t_item.icon;
                        const is_active = location.pathname === t_item.path || location.pathname.startsWith(`${t_item.path}/`);

                        return (
                            <button
                                key={t_item.path}
                                type="button"
                                onClick={() => navigate(t_item.path)}
                                title={t_item.label}
                                className={`topbar-link ${is_active ? "active" : ""}`}
                                aria-current={is_active ? "page" : undefined}
                            >
                                <Icon size={20} className="shrink-0" />
                                <span className="topbar-label">{t_item.label}</span>
                            </button>
                        );
                    })}
                    {isPlatformMounted() && (
                        <a href="/sgrn/" title="Platform" className="topbar-link" style={{ textDecoration: "none" }}>
                            <Home size={20} className="shrink-0" />
                            <span className="topbar-label">Platform</span>
                        </a>
                    )}
                </nav>

                <div className="header-actions">
                    <div className="header-utility-group">
                        <CommandPalette isAdmin={is_admin} />
                        <ThemeToggle />
                    </div>
                    <div className="header-toolbar-sep" aria-hidden="true" />
                    <div className="header-user-area">
                        <div className="header-user-info">
                            <span className="header-user-name">
                                {user?.first_name} {user?.family_name}
                            </span>
                            <span className="header-user-role">{is_admin ? "Admin Access" : "Standard User"}</span>
                        </div>
                        <button onClick={handleSignOutClick} className="header-signout-btn" title="Sign Out">
                            <LogOut size={18} />
                        </button>
                    </div>
                </div>
            </div>
        </header>
    );
};
