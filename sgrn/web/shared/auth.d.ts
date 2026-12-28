export declare const TOKEN_KEY = "SGRN-TOKEN";
export declare const USER_KEY = "user_info";
export declare function readStoredToken(): string;
export declare function saveStoredToken(token: string, user?: unknown): void;
export declare function clearStoredToken(): void;
