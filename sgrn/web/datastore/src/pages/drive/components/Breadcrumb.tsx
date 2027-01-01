// @/pages/drive/components/Breadcrumb.tsx
import { ChevronRight } from "lucide-react";
import type { DragEvent } from "react";
import type { DrivePathNode } from "@sgrn/types";
import { toDisplayDrivePath, domainDisplaySegment, DOMAIN_PATH_PREFIX } from "@/pages/drive/pathDisplay";

interface BreadcrumbProps {
    path: string;
    onNavigate: (path: string) => void;
    trail?: DrivePathNode[];
    onDropToPath?: (target: DrivePathNode | null, e: DragEvent) => void;
}

function getBreadcrumbLabel(t_segment: DrivePathNode): string {
    // If it's a service, display_name is the human name
    if (t_segment.display_name && t_segment.display_name !== t_segment.name) {
        return t_segment.display_name;
    }
    return t_segment.display_name || t_segment.name;
}

export function Breadcrumb({ path: t_path, onNavigate: t_on_navigate, trail: t_trail, onDropToPath: t_on_drop_to_path }: BreadcrumbProps) {
    // Domain namespaces are rendered as real handles: canonical
    // /domains/<name>/<rest> displays as @<name>/<rest>. The synthetic
    // domain segment navigates back to the namespace root; segments deeper
    // in the trail belong to the in-domain directory tree (their storage
    // rows do not carry the /domains/<name> prefix, so no duplication).
    const domain_segment = domainDisplaySegment(t_path);

    // Fallback when no trail: labels come from the *display* form, segment
    // paths are reconstructed from the canonical path for navigation.
    const is_domain_path = t_path.startsWith(DOMAIN_PATH_PREFIX);
    const raw_pieces = t_path.split("/").filter(Boolean);
    const display_pieces = (is_domain_path ? toDisplayDrivePath(t_path) : t_path).split("/").filter(Boolean);
    const piece_offset = is_domain_path ? 1 : 0; // raw carries the extra "domains" node
    const segments =
        t_trail && t_trail.length > 0
            ? t_trail
            : t_path === "/"
              ? []
              : display_pieces.map((t_label, t_k) => ({
                    name: t_label,
                    path: "/" + raw_pieces.slice(0, t_k + 1 + piece_offset).join("/"),
                }));

    const rendered = domain_segment && t_trail && t_trail.length > 0 ? [domain_segment, ...segments] : segments;

    return (
        <nav className="drive-breadcrumb" aria-label="Breadcrumb">
            <button
                type="button"
                className="drive-breadcrumb-item drive-breadcrumb-root"
                aria-label="Navigate to Drive root"
                onClick={() => t_on_navigate("/")}
                onDragOver={(t_e) => {
                    if (!t_on_drop_to_path) return;
                    t_e.preventDefault();
                    t_e.currentTarget.classList.add("bg-white/10");
                }}
                onDragLeave={(t_e) => {
                    t_e.currentTarget.classList.remove("bg-white/10");
                }}
                onDrop={(t_e) => {
                    if (!t_on_drop_to_path) return;
                    t_e.preventDefault();
                    t_e.stopPropagation();
                    t_e.currentTarget.classList.remove("bg-white/10");
                    t_on_drop_to_path(null, t_e);
                }}
                title="Go to root"
            />

            {rendered.map((t_segment, t_index) => {
                const segment_path = t_segment.path;
                const is_last = t_index === rendered.length - 1;
                const label = "display_name" in t_segment ? getBreadcrumbLabel(t_segment as DrivePathNode) : t_segment.name;

                return (
                    <span key={segment_path} className="drive-breadcrumb-segment">
                        <ChevronRight size={14} className="drive-breadcrumb-separator" />
                        <button
                            type="button"
                            className={`drive-breadcrumb-item ${is_last ? "drive-breadcrumb-current" : ""}`}
                            aria-current={is_last ? "page" : undefined}
                            onClick={() => t_on_navigate(segment_path)}
                            disabled={is_last}
                            onDragOver={(t_e) => {
                                if (!t_on_drop_to_path || is_last) return;
                                t_e.preventDefault();
                                t_e.currentTarget.classList.add("bg-white/10");
                            }}
                            onDragLeave={(t_e) => {
                                t_e.currentTarget.classList.remove("bg-white/10");
                            }}
                            onDrop={(t_e) => {
                                if (!t_on_drop_to_path || is_last) return;
                                t_e.preventDefault();
                                t_e.stopPropagation();
                                t_e.currentTarget.classList.remove("bg-white/10");
                                t_on_drop_to_path(t_segment as DrivePathNode, t_e);
                            }}
                        >
                            {label}
                        </button>
                    </span>
                );
            })}
        </nav>
    );
}
