export type Theme = "light" | "dark" | "jet-black" | "ayu-dark" | "catppuccin" | "dracula" | "nord" | "gruvbox" | "tokyo-night" | "retro";

export interface ThemeOption {
    id: Theme;
    name: string;
    preview: {
        bg: string;
        text: string;
        accent: string;
    };
}

export const THEME_STORAGE_KEY = "theme";

/** Themes shown in the selector — professional / government-style defaults. */
export const THEME_OPTIONS: ThemeOption[] = [
    {
        id: "light",
        name: "Light",
        preview: { bg: "#e8eaec", text: "#111314", accent: "#006a96" },
    },
    {
        id: "dark",
        name: "Dark",
        preview: { bg: "#1c1c1c", text: "#dcdcdc", accent: "#0090c4" },
    },
    {
        id: "jet-black",
        name: "Slate",
        preview: { bg: "#0f172a", text: "#e2e8f0", accent: "#0090c4" },
    },
    {
        id: "ayu-dark",
        name: "Ayu Dark",
        preview: { bg: "#0f1419", text: "#d3d8db", accent: "#f29e74" },
    },
    {
        id: "nord",
        name: "Nord",
        preview: { bg: "#2e3440", text: "#d8dee9", accent: "#88c0d0" },
    },
    {
        id: "dracula",
        name: "Dracula",
        preview: { bg: "#282a36", text: "#f8f8f2", accent: "#bd93f9" },
    },
    {
        id: "catppuccin",
        name: "Catppuccin",
        preview: { bg: "#1e1e2e", text: "#cdd6f4", accent: "#89b4fa" },
    },
    {
        id: "gruvbox",
        name: "Gruvbox",
        preview: { bg: "#282828", text: "#ebdbb2", accent: "#fabd2f" },
    },
    {
        id: "tokyo-night",
        name: "Tokyo Night",
        preview: { bg: "#1a1b26", text: "#c0caf5", accent: "#7aa2f7" },
    },
    {
        id: "retro",
        name: "Retro",
        preview: { bg: "#002b00", text: "#7fff00", accent: "#00ff00" },
    },
];

/** Every theme class ever emitted — used to strip old classes on switch. */
export const ALL_THEME_IDS: Theme[] = [
    "light",
    "dark",
    "jet-black",
    "ayu-dark",
    "catppuccin",
    "dracula",
    "nord",
    "gruvbox",
    "tokyo-night",
    "retro",
];

const DEFAULT_THEME: Theme = "light";

const SELECTABLE_THEMES: Theme[] = THEME_OPTIONS.map((t_option) => t_option.id);

export function isTheme(t_value: string | null): t_value is Theme {
    if (!t_value) return false;
    return ALL_THEME_IDS.includes(t_value as Theme);
}

export function getStoredTheme(): Theme {
    const saved = localStorage.getItem(THEME_STORAGE_KEY);
    if (isTheme(saved) && SELECTABLE_THEMES.includes(saved)) {
        return saved;
    }
    return DEFAULT_THEME;
}

export function applyTheme(t_theme: Theme) {
    const root = document.documentElement;

    ALL_THEME_IDS.forEach((t_id) => {
        root.classList.remove(t_id);
    });

    root.classList.add(t_theme);
    root.dataset.theme = t_theme;
    root.style.colorScheme = t_theme === "light" ? "light" : "dark";
    localStorage.setItem(THEME_STORAGE_KEY, t_theme);
}
