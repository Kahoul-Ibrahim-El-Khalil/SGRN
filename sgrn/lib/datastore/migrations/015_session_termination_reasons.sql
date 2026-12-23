-- Keep existing databases aligned with core.sql for every SessionStore
-- revocation path.  The generated PostgreSQL constraint name is stable for
-- this column, and DROP/ADD makes the migration safe to re-run.
ALTER TABLE core.sessions
    DROP CONSTRAINT IF EXISTS sessions_termination_reason_check;

ALTER TABLE core.sessions
    ADD CONSTRAINT sessions_termination_reason_check CHECK (
        termination_reason in (
            'logout',
            'expired',
            'revoked',
            'password_changed',
            'reconnected',
            'admin_revoked',
            'idle_timeout'
        )
    );

SELECT 'core.sessions termination reasons updated' AS migration_status;
