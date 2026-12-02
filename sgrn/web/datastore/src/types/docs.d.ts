declare module "virtual:datastore-docs" {
    export type DocAudience = "user" | "admin" | "developer" | "operator";

    export type DocSectionId =
        "overview" | "getting-started" | "user-guide" | "administration" | "api" | "sdk" | "operations" | "architecture";

    export interface DocSectionMeta {
        id: DocSectionId;
        title: string;
        description: string;
        order: number;
    }

    export interface DocHeading {
        level: number;
        text: string;
        id: string;
    }

    export interface DocFrontmatter {
        title: string;
        description: string;
        section: DocSectionId;
        audience: DocAudience[];
        tags: string[];
        order: number;
        related_route?: string;
        hidden?: boolean;
    }

    export interface DocArticle {
        id: string;
        slug: string;
        sourcePath: string;
        meta: DocFrontmatter;
        content: string;
        headings: DocHeading[];
        plainText: string;
    }

    export interface DocBundle {
        sections: DocSectionMeta[];
        articles: DocArticle[];
        assets: Record<string, string>;
    }

    export const DOC_BUNDLE: DocBundle;
    export default DOC_BUNDLE;
}
