import { Download, Edit3, Info, Trash2 } from "lucide-react";
import type { DriveFolder } from "@sgrn/types";
import type { DriveItem } from "@/pages/drive/types";
import { FileListRowActionButton } from "./FileListRowActionButton";

interface FileListFolderActionsProps {
    folder: DriveFolder;
    onFolderDownload?: (folder: DriveFolder) => void;
    onInfo?: (item: DriveItem, type: "file" | "folder") => void;
    onRename?: (item: DriveItem, type: "file" | "folder") => void;
    onDelete?: (item: DriveItem, type: "file" | "folder") => void;
}

export function FileListFolderActions({
    folder: t_folder,
    onFolderDownload: t_on_folder_download,
    onInfo: t_on_info,
    onRename: t_on_rename,
    onDelete: t_on_delete,
}: FileListFolderActionsProps) {
    return (
        <div className="drive-row-actions opacity-0 group-hover:opacity-100 transition-opacity">
            {t_on_folder_download && (
                <FileListRowActionButton icon={Download} label="Download folder" onClick={() => t_on_folder_download(t_folder)} />
            )}
            {t_on_info && <FileListRowActionButton icon={Info} label="Folder information" onClick={() => t_on_info(t_folder, "folder")} />}
            {t_on_rename && <FileListRowActionButton icon={Edit3} label="Rename folder" onClick={() => t_on_rename(t_folder, "folder")} />}
            {t_on_delete && (
                <FileListRowActionButton icon={Trash2} label="Delete folder" danger onClick={() => t_on_delete(t_folder, "folder")} />
            )}
        </div>
    );
}
