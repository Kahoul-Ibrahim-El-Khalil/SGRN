import { useNavigate, useLocation } from "react-router-dom";
import { useAuth } from "@/contexts/AuthContext";
import { APP_NAV_ITEMS } from "@/config/navigation";

export const MobileNav = () => {
    const navigate = useNavigate();
    const location = useLocation();
    const { user } = useAuth();

    const is_admin = user
        ? user.is_platform_admin === true ||
          (user.admin_level ?? 0) >= 2 ||
          (typeof user.role === "string" ? user.role === "admin" : user.role?.name === "admin")
        : false;
    const visible_items = APP_NAV_ITEMS.filter((t_item) => !t_item.adminOnly || is_admin);

    return (
        <nav className="mobile-nav" aria-label="Main navigation">
            {visible_items.map((t_item) => {
                const Icon = t_item.icon;
                const is_active = location.pathname === t_item.path;

                return (
                    <button
                        key={t_item.path}
                        type="button"
                        onClick={() => navigate(t_item.path)}
                        className={`mobile-nav-link ${is_active ? "active" : ""}`}
                        aria-current={is_active ? "page" : undefined}
                    >
                        <Icon size={20} strokeWidth={is_active ? 2.25 : 2} />
                        <span>{t_item.label}</span>
                    </button>
                );
            })}
        </nav>
    );
};
