import { useCallback, useEffect, useRef, useState } from "react";
import type { DriveFile } from "@sgrn/types";
import type { StorageScope } from "@/pages/drive/api";
import { listFileVersions, pruneFileVersions, restoreFileVersion, downloadFileVersion, type FileVersion } from "@/pages/drive/versioning";

export interface FileVersionHistoryState {
    versions: FileVersion[];
    loading: boolean;
    busyVersionNo: number | null;
    error: string | null;
    keepInput: number;
}

const INITIAL_STATE: FileVersionHistoryState = {
    versions: [],
    loading: true,
    busyVersionNo: null,
    error: null,
    keepInput: 10,
};

/** Clamp a retention input to a whole number of versions, never below 1. */
export function normalizeKeepCount(t_value: number): number {
    return Math.max(1, Math.floor(Number.isFinite(t_value) ? t_value : 1));
}

interface UseFileVersionHistoryOptions {
    file: DriveFile;
    scope: StorageScope;
    onChanged?: () => void;
}

export function useFileVersionHistory({ file: t_file, scope: t_scope, onChanged: t_on_changed }: UseFileVersionHistoryOptions) {
    const [state, setState] = useState<FileVersionHistoryState>(INITIAL_STATE);
    const request_generation = useRef(0);
    const mounted = useRef(false);
    const file_identity = `${t_file.id}:${t_file.path}:${t_scope}`;
    const active_file_identity = useRef(file_identity);

    const patch = useCallback((t_next: Partial<FileVersionHistoryState>) => {
        if (mounted.current) setState((t_current) => ({ ...t_current, ...t_next }));
    }, []);

    const reload = useCallback(async (): Promise<void> => {
        const generation = ++request_generation.current;
        patch({ loading: true, error: null });

        try {
            const result = await listFileVersions(t_file.path, t_scope);
            if (generation !== request_generation.current || active_file_identity.current !== file_identity) return;
            if ("error" in result) {
                patch({ loading: false, versions: [], error: result.error || "Unable to load version history." });
            } else {
                patch({ loading: false, versions: result.data });
            }
        } catch (error: unknown) {
            if (generation !== request_generation.current || active_file_identity.current !== file_identity) return;
            patch({
                loading: false,
                versions: [],
                error: error instanceof Error ? error.message : "Unable to load version history.",
            });
        }
    }, [t_file.path, file_identity, t_scope, patch]);

    useEffect(() => {
        mounted.current = true;
        active_file_identity.current = file_identity;
        patch({ ...INITIAL_STATE });
        void reload();

        return () => {
            mounted.current = false;
            request_generation.current += 1;
        };
    }, [file_identity, patch, reload]);

    const restore = useCallback(
        async (t_version: FileVersion): Promise<void> => {
            const identity = file_identity;
            patch({ busyVersionNo: t_version.version_no, error: null });
            try {
                const result = await restoreFileVersion(t_file.path, t_version.version_no, t_scope);
                if (active_file_identity.current !== identity) return;
                if ("error" in result) {
                    patch({ error: result.error || "Failed to restore version." });
                    return;
                }
                await reload();
                if (active_file_identity.current === identity) t_on_changed?.();
            } catch (error: unknown) {
                if (active_file_identity.current === identity) {
                    patch({ error: error instanceof Error ? error.message : "Failed to restore version." });
                }
            } finally {
                if (active_file_identity.current === identity) patch({ busyVersionNo: null });
            }
        },
        [t_file.path, file_identity, t_scope, patch, reload, t_on_changed],
    );

    const download = useCallback(
        async (t_version: FileVersion): Promise<void> => {
            const identity = file_identity;
            patch({ busyVersionNo: t_version.version_no, error: null });
            try {
                const result = await downloadFileVersion(t_file.path, t_file.name, t_version.version_no, t_scope);
                if (active_file_identity.current === identity && "error" in result) {
                    patch({ error: result.error || "Failed to download version." });
                }
            } catch (error: unknown) {
                if (active_file_identity.current === identity) {
                    patch({ error: error instanceof Error ? error.message : "Failed to download version." });
                }
            } finally {
                if (active_file_identity.current === identity) patch({ busyVersionNo: null });
            }
        },
        [t_file.path, t_file.name, file_identity, t_scope, patch],
    );

    const prune = useCallback(async (): Promise<void> => {
        const identity = file_identity;
        const keep = normalizeKeepCount(state.keepInput);
        patch({ busyVersionNo: -1, error: null });
        try {
            const result = await pruneFileVersions(t_file.path, keep, t_scope);
            if (active_file_identity.current !== identity) return;
            if ("error" in result) {
                patch({ error: result.error || "Failed to prune version history." });
                return;
            }
            await reload();
            if (active_file_identity.current === identity) t_on_changed?.();
        } catch (error: unknown) {
            if (active_file_identity.current === identity) {
                patch({ error: error instanceof Error ? error.message : "Failed to prune version history." });
            }
        } finally {
            if (active_file_identity.current === identity) patch({ busyVersionNo: null });
        }
    }, [state.keepInput, t_file.path, file_identity, t_scope, patch, reload, t_on_changed]);

    const setKeepInput = useCallback((t_keep_input: number) => patch({ keepInput: t_keep_input }), [patch]);

    return { state, reload, restore, download, prune, setKeepInput };
}
