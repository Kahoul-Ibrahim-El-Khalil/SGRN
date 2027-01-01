import { useState, useCallback } from "react";

/**
 * Syncs a tab/view string state with a URL query parameter (`?tab=...`) so
 * reloading the page preserves the active admin section.
 */
export function useQueryTab<T extends string>(t_param: string, t_default_value: T, t_valid_values: readonly T[]): [T, (next: T) => void] {
    const [value, setValue] = useState<T>(() => {
        try {
            const raw = new URLSearchParams(window.location.search).get(t_param);
            if (raw && (t_valid_values as readonly string[]).includes(raw)) {
                return raw as T;
            }
        } catch {
            // ignore SSR / restricted window.location
        }
        return t_default_value;
    });

    const setTab = useCallback(
        (t_next: T) => {
            setValue(t_next);
            try {
                const url = new URL(window.location.href);
                if (t_next === t_default_value) {
                    url.searchParams.delete(t_param);
                } else {
                    url.searchParams.set(t_param, t_next);
                }
                window.history.replaceState({}, "", url.toString());
            } catch {
                // ignore
            }
        },
        [t_param, t_default_value],
    );

    return [value, setTab];
}
