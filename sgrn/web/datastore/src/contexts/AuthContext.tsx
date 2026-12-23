import React, { createContext, useContext, useState, useEffect, useCallback, useMemo } from "react";

import type { User } from "@/pages/signin/types"; // Assumes you have the User type defined in types/index.ts
import { appPath } from "@/lib/appPath";

interface AuthContextType {
    user: User | null;
    token: string | null;
    isAuthenticated: boolean;
    isLoading: boolean;
    login: (t_user_data: User, t_token: string) => void;
    logout: () => void;
}

const AuthContext = createContext<AuthContextType | undefined>(undefined);

export function AuthProvider({ children }: { children: React.ReactNode }) {
    const [user, setUser] = useState<User | null>(null);
    const [token, setToken] = useState<string | null>(null);
    const [isLoading, setIsLoading] = useState(true);

    // Initialize state from storage on application load
    useEffect(() => {
        async function restore() {
            try {
                const storedUser = sessionStorage.getItem("user_info") || localStorage.getItem("user_info");
                const storedToken =
                    sessionStorage.getItem("SGRN-TOKEN") ||
                    localStorage.getItem("SGRN-TOKEN") ||
                    document.cookie
                        .split(";")
                        .map((part) => part.trim())
                        .find((part) => part.startsWith("SGRN_SESSION="))
                        ?.slice("SGRN_SESSION=".length);

                if (storedToken) {
                    const token = decodeURIComponent(storedToken);
                    let userData: User | null = storedUser ? JSON.parse(storedUser) : null;

                    // A session created by another SGRN application may only have
                    // the shared cookie. Resolve enough identity to enter Drive;
                    // the datastore remains authoritative for every API request.
                    if (!userData) {
                        const response = await fetch("/api/v1/auth/introspect", {
                            headers: { Accept: "application/json", Authorization: `Bearer ${token}` },
                            credentials: "include",
                        });
                        if (!response.ok) throw new Error("shared session is no longer valid");
                        const claims = (await response.json()) as {
                            id?: number;
                            email?: string;
                            organisation?: string;
                            domain?: string;
                            admin_level?: number;
                            is_platform_admin?: boolean;
                        };
                        userData = {
                            id: claims.id ?? 0,
                            first_name: "",
                            family_name: "",
                            email: claims.email ?? "",
                            phone_number: "",
                            role: "operator",
                            organisation: claims.organisation ?? "",
                            domain: claims.domain ?? "",
                            created_at: "",
                            is_active: true,
                            admin_level: claims.admin_level ?? 0,
                            is_platform_admin: claims.is_platform_admin ?? false,
                        };
                    }

                    if (userData) {
                        setUser(userData);
                        setToken(token);
                        sessionStorage.setItem("SGRN-TOKEN", token);
                        sessionStorage.setItem("user_info", JSON.stringify(userData));
                    }
                }
            } catch (error) {
                console.error("Failed to restore authentication state:", error);
                sessionStorage.removeItem("user_info");
                sessionStorage.removeItem("SGRN-TOKEN");
            } finally {
                setIsLoading(false);
            }
        }
        void restore();
    }, []);

    const login = useCallback((t_user_data: User, t_token: string) => {
        setUser(t_user_data);
        setToken(t_token);

        sessionStorage.setItem("user_info", JSON.stringify(t_user_data));
        sessionStorage.setItem("SGRN-TOKEN", t_token);
    }, []);

    const logout = useCallback(() => {
        setUser(null);
        setToken(null);

        sessionStorage.removeItem("user_info");
        sessionStorage.removeItem("SGRN-TOKEN");
        localStorage.removeItem("user_info");
        localStorage.removeItem("SGRN-TOKEN");

        window.location.href = appPath("/signin");
    }, []);

    const value = useMemo(
        () => ({ user, token, isAuthenticated: !!user, isLoading, login, logout }),
        [user, token, isLoading, login, logout],
    );

    return <AuthContext.Provider value={value}>{children}</AuthContext.Provider>;
}

export function useAuth() {
    const context = useContext(AuthContext);
    if (context === undefined) {
        throw new Error("useAuth must be used within an AuthProvider");
    }
    return context;
}
