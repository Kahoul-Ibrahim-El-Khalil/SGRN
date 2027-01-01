// @/App.tsx
import { Suspense, lazy } from "react";
import { Routes, Route, Navigate } from "react-router-dom";
import { Loader2 } from "lucide-react";

import { AuthProvider, useAuth } from "@/contexts/AuthContext";
import { EventProvider } from "@/contexts/EventContext";
import { HelpProvider } from "@/contexts/HelpContext";
import { EventNotification } from "@/components/EventNotification";
import { EventHandlerInit } from "@/components/EventHandlerInit";
import { HelpDrawer } from "@/components/HelpDrawer";
import { useEffect } from "react";
import { applyTheme, getStoredTheme } from "@/lib/theme";

// Lazy load pages
const SignInPage = lazy(() => import("@/pages/signin/page"));
const DrivePage = lazy(() => import("@/pages/drive/page"));
const AdminPage = lazy(() => import("@/pages/admin/page"));
const ProfilePage = lazy(() => import("@/pages/profile/page"));
const SearchPage = lazy(() => import("@/pages/search/page"));
const IndexingPage = lazy(() => import("@/pages/indexing/page"));
const DocsPage = lazy(() => import("@/pages/docs/page"));

// ============================================================================
// PAGE LOADER
// ============================================================================

const PageLoader = () => (
    <div className="page-loader">
        <Loader2 className="page-loader-spinner" />
        <span className="page-loader-text">Loading Environment...</span>
    </div>
);

// ============================================================================
// PROTECTED ROUTE WRAPPER
// ============================================================================

interface ProtectedRouteProps {
    children: React.ReactNode;
    adminOnly?: boolean;
}

const ProtectedRoute = ({ children: t_children, adminOnly: t_admin_only = false }: ProtectedRouteProps) => {
    const { isAuthenticated: is_authenticated, isLoading: is_loading, user } = useAuth();

    if (is_loading) return <PageLoader />;

    if (!is_authenticated) {
        return <Navigate to="/signin" replace />;
    }

    if (t_admin_only && user) {
        // Gate on core.admin_level (server-resolved), not the legacy role
        // column: organisation (2) and platform (3) admins may enter.
        const admin_level = user.is_platform_admin === true ? 3 : (user.admin_level ?? 0);
        if (admin_level < 2) {
            return <Navigate to="/drive" replace />;
        }
    }

    return <>{t_children}</>;
};

// ============================================================================
// MAIN APP COMPONENT
// ============================================================================

function App() {
    useEffect(() => {
        applyTheme(getStoredTheme());
    }, []);

    return (
        <EventProvider>
            <AuthProvider>
                <HelpProvider>
                    <EventHandlerInit />

                    <Suspense fallback={<PageLoader />}>
                        <Routes>
                            {/* Public Routes */}
                            {/* The platform front already authenticated the user. Opening the
                                datastore namespace should land on Drive; ProtectedRoute still
                                sends genuinely anonymous visitors to signin. */}
                            <Route path="/" element={<Navigate to="/drive" replace />} />
                            <Route path="/signin" element={<SignInPage />} />

                            <Route
                                path="/drive"
                                element={
                                    <ProtectedRoute>
                                        <DrivePage />
                                    </ProtectedRoute>
                                }
                            />

                            <Route
                                path="/profile"
                                element={
                                    <ProtectedRoute>
                                        <ProfilePage />
                                    </ProtectedRoute>
                                }
                            />

                            <Route
                                path="/docs"
                                element={
                                    <ProtectedRoute>
                                        <DocsPage />
                                    </ProtectedRoute>
                                }
                            />

                            <Route
                                path="/docs/*"
                                element={
                                    <ProtectedRoute>
                                        <DocsPage />
                                    </ProtectedRoute>
                                }
                            />

                            <Route
                                path="/search"
                                element={
                                    <ProtectedRoute adminOnly>
                                        <SearchPage />
                                    </ProtectedRoute>
                                }
                            />

                            <Route
                                path="/indexing"
                                element={
                                    <ProtectedRoute adminOnly>
                                        <IndexingPage />
                                    </ProtectedRoute>
                                }
                            />

                            {/* Protected Admin Routes */}
                            <Route
                                path="/admin"
                                element={
                                    <ProtectedRoute adminOnly>
                                        <AdminPage />
                                    </ProtectedRoute>
                                }
                            />
                            {/* Catch all - redirect to drive (ProtectedRoute handles sign-in) */}
                            <Route path="*" element={<Navigate to="/drive" replace />} />
                        </Routes>
                    </Suspense>

                    <HelpDrawer />
                    <EventNotification />
                </HelpProvider>
            </AuthProvider>
        </EventProvider>
    );
}

export default App;
