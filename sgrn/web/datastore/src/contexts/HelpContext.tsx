import { createContext, useCallback, useContext, useState, type ReactNode } from "react";
import { CONTEXTUAL_HELP_TARGETS, type ContextualHelpKey, type ContextualHelpTarget } from "@/docs/docsCatalog";

interface HelpDrawerState {
    isOpen: boolean;
    articleId: string | null;
    hash?: string;
}

interface HelpContextValue {
    drawer: HelpDrawerState;
    openHelp: (articleId: string, hash?: string) => void;
    openHelpTopic: (topic: ContextualHelpKey) => void;
    closeHelp: () => void;
}

const HelpContext = createContext<HelpContextValue | undefined>(undefined);

export function HelpProvider({ children: t_children }: { children: ReactNode }) {
    const [drawer, setDrawer] = useState<HelpDrawerState>({
        isOpen: false,
        articleId: null,
        hash: undefined,
    });

    const openHelp = useCallback((t_article_id: string, t_hash?: string) => {
        setDrawer({ isOpen: true, articleId: t_article_id, hash: t_hash });
    }, []);

    const openHelpTopic = useCallback((t_topic: ContextualHelpKey) => {
        const target: ContextualHelpTarget = CONTEXTUAL_HELP_TARGETS[t_topic];
        setDrawer({ isOpen: true, articleId: target.articleId, hash: target.hash });
    }, []);

    const closeHelp = useCallback(() => {
        setDrawer((t_prev) => ({ ...t_prev, isOpen: false }));
    }, []);

    return <HelpContext.Provider value={{ drawer, openHelp, openHelpTopic, closeHelp }}>{t_children}</HelpContext.Provider>;
}

export function useHelp(): HelpContextValue {
    const ctx = useContext(HelpContext);
    if (!ctx) {
        throw new Error("useHelp must be used inside a HelpProvider");
    }
    return ctx;
}
