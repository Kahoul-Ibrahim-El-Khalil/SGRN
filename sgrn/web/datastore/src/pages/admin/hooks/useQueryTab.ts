import { useState, useCallback } from "react";

/**
 * Syncs a tab/view string state with a URL query parameter (`?tab=...`) so
 * reloading the page preserves the active admin section.
 */
export function useQueryTab<T extends string>(param: string, defaultValue: T, validValues: readonly T[]): [T, (next: T) => void] {
    const [value, setValue] = useState<T>(() => {
        try {
            const raw = new URLSearchParams(window.location.search).get(param);
            if (raw && (validValues as readonly string[]).includes(raw)) {
                return raw as T;
            }
        } catch {
            // ignore SSR / restricted window.location
        }
        return defaultValue;
    });

    const setTab = useCallback(
        (next: T) => {
            setValue(next);
            try {
                const url = new URL(window.location.href);
                if (next === defaultValue) {
                    url.searchParams.delete(param);
                } else {
                    url.searchParams.set(param, next);
                }
                window.history.replaceState({}, "", url.toString());
            } catch {
                // ignore
            }
        },
        [param, defaultValue],
    );

    return [value, setTab];
}
