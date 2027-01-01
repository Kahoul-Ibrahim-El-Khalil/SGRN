import { useEffect, useRef, useState } from "react";
import { useNavigate } from "react-router-dom";
import { ListOrdered, Search } from "lucide-react";
import { APP_NAV_ITEMS, type NavItem } from "@/config/navigation";

const EXTRA_ITEMS: NavItem[] = [{ path: "/indexing", label: "Indexing queue", icon: ListOrdered, adminOnly: true }];

export function CommandPalette({ isAdmin: t_is_admin }: { isAdmin: boolean }) {
    const dialog = useRef<HTMLDialogElement>(null);
    const [query, setQuery] = useState("");
    const [index, setIndex] = useState(0);
    const navigate = useNavigate();
    const items = [...APP_NAV_ITEMS, ...EXTRA_ITEMS].filter(
        (t_item) => (!t_item.adminOnly || t_is_admin) && t_item.label.toLowerCase().includes(query.trim().toLowerCase()),
    );

    const open = () => {
        if (dialog.current?.open) return;
        setQuery("");
        setIndex(0);
        dialog.current?.showModal();
    };

    useEffect(() => {
        const onKey = (t_e: KeyboardEvent) => {
            if ((t_e.ctrlKey || t_e.metaKey) && t_e.key.toLowerCase() === "k") {
                t_e.preventDefault();
                open();
            }
        };
        window.addEventListener("keydown", onKey);
        return () => window.removeEventListener("keydown", onKey);
    }, []);

    const go = (t_item?: NavItem) => {
        if (!t_item) return;
        dialog.current?.close();
        navigate(t_item.path);
    };

    const onKeyDown = (t_e: React.KeyboardEvent) => {
        if (t_e.key === "ArrowDown" || t_e.key === "ArrowUp") {
            t_e.preventDefault();
            const step = t_e.key === "ArrowDown" ? 1 : -1;
            setIndex((t_i) => (t_i + step + items.length) % Math.max(items.length, 1));
        } else if (t_e.key === "Enter") {
            t_e.preventDefault();
            go(items[index]);
        }
    };

    return (
        <>
            <button type="button" className="palette-trigger" onClick={open} title="Go to (Ctrl+K)">
                <Search size={14} />
                <kbd>Ctrl K</kbd>
            </button>
            <dialog ref={dialog} className="palette" aria-label="Go to page">
                <input
                    autoFocus
                    value={query}
                    placeholder="Go to…"
                    aria-label="Filter pages"
                    onChange={(t_e) => {
                        setQuery(t_e.target.value);
                        setIndex(0);
                    }}
                    onKeyDown={onKeyDown}
                />
                {items.map((t_item, t_i) => (
                    <button key={t_item.path} type="button" aria-selected={t_i === index} onClick={() => go(t_item)}>
                        <t_item.icon size={16} />
                        {t_item.label}
                    </button>
                ))}
                {items.length === 0 && <p>No page matches “{query}”.</p>}
            </dialog>
        </>
    );
}
