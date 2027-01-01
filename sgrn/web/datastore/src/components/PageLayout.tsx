// @/components/PageLayout.tsx
import { TopBar } from "@/components/TopBar";
import { MobileNav } from "@/components/MobileNav";

interface PageLayoutProps {
    children: React.ReactNode;
    className?: string;
    title?: string;
}

export const PageLayout = ({ children: t_children, className: t_class_name = "", title: t_title }: PageLayoutProps) => {
    return (
        <div className="desktop-shell">
            <TopBar />

            <main className="desktop-main">
                <div className={`desktop-content ${t_class_name}`}>
                    {t_title && (
                        <div className="page-header">
                            <h1 className="page-title">{t_title}</h1>
                            <div className="page-header-line" />
                        </div>
                    )}
                    {t_children}
                </div>
                <MobileNav />
            </main>
        </div>
    );
};
