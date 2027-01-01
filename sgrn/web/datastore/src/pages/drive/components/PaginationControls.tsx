import { ChevronLeft, ChevronRight } from "lucide-react";

interface PaginationControlsProps {
    currentPage: number;
    totalPages: number;
    onPrev: () => void;
    onNext: () => void;
}

export function PaginationControls({
    currentPage: t_current_page,
    totalPages: t_total_pages,
    onPrev: t_on_prev,
    onNext: t_on_next,
}: PaginationControlsProps) {
    const safe_total_pages = Math.max(1, t_total_pages);
    const safe_current_page = Math.min(Math.max(1, t_current_page), safe_total_pages);

    return (
        <nav className="drive-pagination" aria-label="Directory pages">
            <button
                type="button"
                onClick={t_on_prev}
                disabled={safe_current_page === 1}
                className="btn-desktop px-3"
                aria-label="Previous page"
            >
                <ChevronLeft size={16} />
            </button>
            <div className="drive-pagination-info" aria-live="polite">
                Page <span className="text-foreground">{safe_current_page}</span> of{" "}
                <span className="text-foreground">{safe_total_pages}</span>
            </div>
            <button
                type="button"
                onClick={t_on_next}
                disabled={safe_current_page === safe_total_pages}
                className="btn-desktop px-3"
                aria-label="Next page"
            >
                <ChevronRight size={16} />
            </button>
        </nav>
    );
}
