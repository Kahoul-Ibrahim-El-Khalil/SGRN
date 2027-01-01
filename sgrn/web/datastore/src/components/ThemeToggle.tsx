import { useState, useEffect, useCallback } from "react";
import { Palette, Check } from "lucide-react";
import { DropdownMenu, DropdownMenuContent, DropdownMenuItem, DropdownMenuTrigger } from "@/components/ui/dropdown-menu";
import { Button } from "@/components/ui/button";
import { THEME_OPTIONS, applyTheme, getStoredTheme, isTheme, type Theme } from "@/lib/theme";

export default function ThemeToggle() {
    const [current_theme, setCurrentTheme] = useState<Theme>(() => getStoredTheme());

    useEffect(() => {
        applyTheme(current_theme);
    }, [current_theme]);

    const selectTheme = useCallback((t_theme: Theme) => {
        applyTheme(t_theme);
        setCurrentTheme(t_theme);
    }, []);

    const current_theme_option = THEME_OPTIONS.find((t_t) => t_t.id === current_theme) ?? THEME_OPTIONS[0];

    return (
        <DropdownMenu>
            <DropdownMenuTrigger asChild>
                <Button variant="outline" className="theme-toggle-trigger" aria-label="Select color theme">
                    <Palette size={18} className="text-primary shrink-0" />
                    <div className="theme-toggle-label-group">
                        <span className="theme-toggle-top-label">Theme</span>
                        <span className="theme-toggle-value">{current_theme_option.name}</span>
                    </div>
                </Button>
            </DropdownMenuTrigger>

            <DropdownMenuContent align="end" className="theme-toggle-content">
                <div className="theme-toggle-header">
                    <span className="theme-toggle-header-text">Appearance</span>
                </div>

                {THEME_OPTIONS.map((t_theme) => (
                    <DropdownMenuItem
                        key={t_theme.id}
                        onSelect={(t_event) => {
                            t_event.preventDefault();
                            if (isTheme(t_theme.id)) {
                                selectTheme(t_theme.id);
                            }
                        }}
                        className={`theme-toggle-item ${current_theme === t_theme.id ? "theme-toggle-item-active" : ""}`}
                    >
                        <div className="theme-toggle-preview-group" aria-hidden="true">
                            <div className="theme-toggle-preview-block" style={{ "--swatch": t_theme.preview.bg } as React.CSSProperties} />
                            <div
                                className="theme-toggle-preview-block"
                                style={{ "--swatch": t_theme.preview.accent } as React.CSSProperties}
                            />
                        </div>
                        <span className="theme-toggle-name">{t_theme.name}</span>
                        {current_theme === t_theme.id && <Check size={16} className="text-primary shrink-0" />}
                    </DropdownMenuItem>
                ))}
            </DropdownMenuContent>
        </DropdownMenu>
    );
}
