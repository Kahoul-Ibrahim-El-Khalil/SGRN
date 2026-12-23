\set on_error_stop true
\echo 'INITIALIZING SGRN DATABASE'

drop database if exists ${POSTGRES_DB} with (force);

CREATE DATABASE ${POSTGRES_DB}
    ENCODING    = 'UTF8'
    LC_COLLATE  = 'en_US.UTF-8'
    LC_CTYPE    = 'en_US.UTF-8';
\c ${POSTGRES_DB}

create extension if not exists pgcrypto;

\i schemas/init.sql
\i roles.sql
\i views/init.sql
\i functions/init.sql
\i seeding.sql
-- These files are development/test fixtures. Their bodies are guarded by
-- SGRN_DEV_INSTALL and are inert for a normal production install.
\i seed_test_automated_service.sql
\i seed_dev_service.sql

\echo 'SGRN DATABASE INITIALIZATION COMPLETE'
