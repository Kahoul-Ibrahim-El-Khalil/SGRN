import { ArrowDown, ArrowUp } from "lucide-react";
import type { DriveSortKey, DriveSortOrder } from "@/pages/drive/api";
import type { ReactElement } from "react";

interface SortHeaderProps {
    label: string;
    sortKey: DriveSortKey;
    activeSortKey: DriveSortKey;
    sortOrder: DriveSortOrder;
    onSort?: (key: DriveSortKey) => void;
}

function SortHeader({
    label: t_label,
    sortKey: t_sort_key,
    activeSortKey: t_active_sort_key,
    sortOrder: t_sort_order,
    onSort: t_on_sort,
}: SortHeaderProps): ReactElement {
    const active = t_active_sort_key === t_sort_key;

    return (
        <th aria-sort={active ? (t_sort_order === "asc" ? "ascending" : "descending") : "none"}>
            {t_on_sort ? (
                <button
                    type="button"
                    onClick={(t_event) => {
                        t_event.stopPropagation();
                        t_on_sort(t_sort_key);
                    }}
                    className={`drive-list-head-btn${active ? " drive-list-head-btn--active" : ""}`}
                    aria-label={`Sort by ${t_label}${active ? (t_sort_order === "asc" ? ", currently ascending" : ", currently descending") : ""}`}
                >
                    <span>{t_label}</span>
                    {active && (t_sort_order === "asc" ? <ArrowUp size={10} /> : <ArrowDown size={10} />)}
                </button>
            ) : (
                t_label
            )}
        </th>
    );
}

interface FileListTableHeaderProps {
    sortBy: DriveSortKey;
    sortOrder: DriveSortOrder;
    onSort?: (key: DriveSortKey) => void;
}

export function FileListTableHeader({ sortBy: t_sort_by, sortOrder: t_sort_order, onSort: t_on_sort }: FileListTableHeaderProps) {
    return (
        <thead>
            <tr>
                <th aria-label="Selection" />
                <th aria-label="Type icon" />
                <SortHeader label="Name" sortKey="name" activeSortKey={t_sort_by} sortOrder={t_sort_order} onSort={t_on_sort} />
                <th>Type</th>
                <SortHeader label="Size" sortKey="size" activeSortKey={t_sort_by} sortOrder={t_sort_order} onSort={t_on_sort} />
                <SortHeader label="Modified" sortKey="modified" activeSortKey={t_sort_by} sortOrder={t_sort_order} onSort={t_on_sort} />
                <th aria-label="Actions" />
            </tr>
        </thead>
    );
}
