import type { DriveMoveItem } from "@/pages/drive/types";
import { isDriveMoveItem } from "@/pages/drive/types";

const DRIVE_MOVE_MIME = "application/x-sgrn-drive-item+json";
const LEGACY_MOVE_MIME = "application/json";

export function writeDriveMoveItem(t_transfer: DataTransfer, t_item: DriveMoveItem): void {
    t_transfer.setData(DRIVE_MOVE_MIME, JSON.stringify(t_item));
    // Keep the legacy type for compatibility with tabs running an older bundle.
    t_transfer.setData(LEGACY_MOVE_MIME, JSON.stringify(t_item));
    t_transfer.effectAllowed = "move";
}

export function readDriveMoveItem(t_transfer: DataTransfer): DriveMoveItem | null {
    const serialized = t_transfer.getData(DRIVE_MOVE_MIME) || t_transfer.getData(LEGACY_MOVE_MIME);
    if (!serialized) return null;

    try {
        const parsed: unknown = JSON.parse(serialized);
        return isDriveMoveItem(parsed) ? parsed : null;
    } catch {
        return null;
    }
}
