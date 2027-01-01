import { useCallback, useState } from "react";
import type { DragEvent } from "react";
import type { DriveFolder } from "@sgrn/types";
import type { DriveMoveItem } from "@/pages/drive/types";
import { readDriveMoveItem, writeDriveMoveItem } from "@/pages/drive/dragAndDrop";

const INTERNAL_DRAG_TYPES = new Set(["application/x-sgrn-drive-item+json", "application/json"]);

export function useFileListDragAndDrop(t_on_move_items?: (items: DriveMoveItem[], targetId: number) => void) {
    const [drag_over_path, setDragOverPath] = useState<string | null>(null);

    const handleDragStart = useCallback(
        (t_event: DragEvent<HTMLElement>, t_item: DriveMoveItem) => {
            if (!t_on_move_items) return;

            t_event.dataTransfer.effectAllowed = "move";
            writeDriveMoveItem(t_event.dataTransfer, t_item);
        },
        [t_on_move_items],
    );

    const handleDragEnd = useCallback(() => {
        setDragOverPath(null);
    }, []);

    const handleFolderDragOver = useCallback(
        (t_event: DragEvent<HTMLElement>, t_folder: DriveFolder) => {
            if (!t_on_move_items || t_folder.id == null) return;

            const is_internal_move = Array.from(t_event.dataTransfer.types).some((t_type) => INTERNAL_DRAG_TYPES.has(t_type));
            if (!is_internal_move) return;

            t_event.preventDefault();
            t_event.dataTransfer.dropEffect = "move";
            setDragOverPath(t_folder.path);
        },
        [t_on_move_items],
    );

    const handleFolderDragLeave = useCallback((t_event: DragEvent<HTMLElement>, t_folder_path: string) => {
        const next_target = t_event.relatedTarget;
        if (typeof Node !== "undefined" && next_target instanceof Node && t_event.currentTarget.contains(next_target)) return;

        setDragOverPath((t_current_path) => (t_current_path === t_folder_path ? null : t_current_path));
    }, []);

    const handleFolderDrop = useCallback(
        (t_event: DragEvent<HTMLElement>, t_target_folder: DriveFolder) => {
            setDragOverPath(null);
            if (!t_on_move_items || t_target_folder.id == null) return;

            const dragged_item = readDriveMoveItem(t_event.dataTransfer);
            // Let the page-level upload drop target handle files dragged from the OS.
            if (!dragged_item) return;

            t_event.preventDefault();
            t_event.stopPropagation();

            // A folder cannot be moved into itself.
            if (dragged_item.type === "folder" && dragged_item.id === t_target_folder.id) return;

            t_on_move_items([dragged_item], t_target_folder.id);
        },
        [t_on_move_items],
    );

    return {
        dragOverPath: drag_over_path,
        handleDragStart,
        handleDragEnd,
        handleFolderDragOver,
        handleFolderDragLeave,
        handleFolderDrop,
    };
}
