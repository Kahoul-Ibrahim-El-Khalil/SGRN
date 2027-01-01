import type { RefObject } from "react";
import { FolderPlus, Loader2 } from "lucide-react";

interface NewFolderPromptProps {
    inputRef: RefObject<HTMLInputElement | null>;
    name: string;
    creating: boolean;
    onChange: (name: string) => void;
    onSubmit: () => void;
    onCancel: () => void;
}

export function NewFolderPrompt({
    inputRef: t_input_ref,
    name: t_name,
    creating: t_creating,
    onChange: t_on_change,
    onSubmit: t_on_submit,
    onCancel: t_on_cancel,
}: NewFolderPromptProps) {
    return (
        <form
            className="drive-new-folder-prompt"
            onSubmit={(t_event) => {
                t_event.preventDefault();
                t_on_submit();
            }}
        >
            <FolderPlus size={16} />
            <input
                ref={t_input_ref}
                type="text"
                className="input-desktop"
                placeholder="New folder name..."
                value={t_name}
                onChange={(t_event) => t_on_change(t_event.currentTarget.value)}
                disabled={t_creating}
                aria-label="New folder name"
                autoComplete="off"
            />
            <button type="submit" className="btn-desktop-primary" disabled={t_creating || !t_name.trim()}>
                {t_creating ? <Loader2 size={14} className="drive-spin" /> : "Create"}
            </button>
            <button type="button" className="btn-desktop-secondary" onClick={t_on_cancel} disabled={t_creating}>
                Cancel
            </button>
        </form>
    );
}
