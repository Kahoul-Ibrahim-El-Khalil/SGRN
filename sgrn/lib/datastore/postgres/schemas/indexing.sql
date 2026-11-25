-- ============================================================================
-- indexing schema — derived index of SGRN documents
-- ============================================================================
-- Provides searchable metadata + extracted text without touching
-- storage.files / storage.objects.  Re-buildable derived artifact.
-- ============================================================================

create schema if not exists indexing;

create table if not exists indexing.jobs (
    id bigint generated always as identity primary key,
    job_type text not null,
    file_id bigint references storage.files(id) on delete cascade,
    status text not null default 'pending' check (status in ('pending','running','completed','failed','cancelled')),
    attempts int not null default 0,
    max_attempts int not null default 5,
    priority int not null default 0,
    available_at timestamptz not null default now(),
    locked_at timestamptz,
    locked_by text,
    last_error text,
    created_at timestamptz not null default now(),
    updated_at timestamptz not null default now(),
    completed_at timestamptz
);
create index if not exists idx_indexing_jobs_ready on indexing.jobs(status, available_at, priority desc, id);
create unique index if not exists uq_indexing_jobs_file_pending on indexing.jobs(job_type, file_id)
    where status in ('pending','running');

-- pg_trgm provides trigram similarity / ILIKE acceleration in addition to
-- the GIN tsvector index for full-text tsquery search.
create extension if not exists pg_trgm;
create extension if not exists unaccent;

-- ----------------------------------------------------------------------------
-- 1. documents table — one row per indexed file, tenant-scoped
-- ----------------------------------------------------------------------------
create table if not exists indexing.documents (
    id                          bigint generated always as identity primary key,

    organisation                text not null,
    domain                      text not null default 'default',
    file_id                     bigint not null
        references storage.files (id) on delete cascade,
    full_path                   text not null,

    -- Denormalised tenant/ownership columns.  They are maintained by the
    -- storage.files trigger below so ACL and search queries never need the
    -- three correlated owner lookups they used to repeat per candidate row.
    domain_id                   int,
    directory_id                bigint,
    owner_user_id               int,
    owner_service_id            int,

    blob_sha512                 varchar(88) not null default '', -- base64url

    -- Lightweight metadata — heavy text lives in indexing.content.
    mime_type                   text,
    extension                   text,
    size_bytes                  bigint not null default 0,
    original_size               bigint not null default 0,

    -- Extraction lifecycle state
    extraction_status           text not null default 'pending'
        check (extraction_status in ('pending', 'extracted', 'failed', 'superseded')),
    extraction_error            text,
    extractor_version           text,                      -- which version produced this result
    extracted_at                timestamptz,               -- when extraction completed

    -- Optional structural summary: parsed headings, TOC, embedded image count,
    -- table positions, etc.  JSONB so the schema is extensible.
    structure                   jsonb not null default '{}',

    -- Tenant ACL guard — the same predicates used by storage-drive.cpp.
    -- Stored as a column for convenience; real enforcement happens in the
    -- application layer / view.
    permission_state            text not null default 'denied'
        check (permission_state in ('allowed', 'denied')),

    -- Audit timestamps
    created_at                  timestamptz not null default now(),
    updated_at                  timestamptz not null default now(),

    -- Tenant-unique constraint
    constraint idx_doc_org_domain_unique unique (organisation, domain, file_id)
);

-- Personal files may not have an organisation owner; authorization is based on
-- the current storage.files owner and the hydrated session context.
alter table indexing.documents alter column organisation drop not null;

-- Helpful indexes for org/domain-scoped searches & lifecycle queries
create index if not exists idx_doc_org_idx
    on indexing.documents (organisation);

create index if not exists idx_doc_org_domain_idx
    on indexing.documents (organisation, domain);

create index if not exists idx_doc_status_idx
    on indexing.documents (extraction_status);

create index if not exists idx_doc_file_id_idx
    on indexing.documents (file_id);

create index if not exists idx_doc_blob_sha512_idx
    on indexing.documents (blob_sha512)
    where blob_sha512 <> '';

-- ----------------------------------------------------------------------------
-- 2. content blobs — extracted text is content-addressed and shared
-- ----------------------------------------------------------------------------
create table if not exists indexing.content_blobs (
    content_sha512 varchar(88) primary key,
    object_id bigint not null unique references storage.objects(id) on delete restrict,
    content_text text not null default '', -- legacy fallback; new content lives in Garage
    content_tsv tsvector,
    created_at timestamptz not null default now()
);

create or replace function indexing.idx_content_blob_fts_update()
returns trigger language plpgsql as $$
begin
    if new.content_tsv is null then
        new.content_tsv := to_tsvector('simple', unaccent(coalesce(new.content_text, '')));
    end if;
    return new;
end;
$$;
drop trigger if exists trg_content_blob_fts_update on indexing.content_blobs;
create trigger trg_content_blob_fts_update before insert or update of content_text
    on indexing.content_blobs for each row execute function indexing.idx_content_blob_fts_update();
create index if not exists idx_content_blob_fts_gin on indexing.content_blobs using gin (content_tsv);
create index if not exists idx_content_blob_trgm_gin on indexing.content_blobs using gin (content_text gin_trgm_ops);
create index if not exists idx_content_blob_search_text_trgm_gin
    on indexing.content_blobs using gin ((left(content_text, 65536)) gin_trgm_ops);

-- 3. document-to-content reference and extraction metadata
create table if not exists indexing.content (
    document_id                 bigint primary key
        references indexing.documents (id) on delete cascade,

    -- SHA-512 of the original logical bytes (plaintext, uncompressed).
    -- Same convention as storage.file_versions.content_sha512 and
    -- storage.objects.sha512.
    content_sha512              varchar(88) not null default '',
    text_blob_sha512            varchar(88) references indexing.content_blobs(content_sha512),

    -- The extracted text / OCR result.  Kept as plain text; a tsvector
    -- is maintained by the trigger below for full-text search.
    content_text                text not null default '',
    content_tsv                 tsvector,

    -- Format hint (pdf, docx, md, txt, etc.) — helps query-time routing.
    format_hint                 text,

    -- Extraction metadata
    extracted_at                timestamptz,
    extractor_ver               text
);

-- ----------------------------------------------------------------------------
-- Legacy inline text remains for backwards compatibility; new writes use blobs.
-- ----------------------------------------------------------------------------
create or replace function indexing.idx_content_fts_update()
returns trigger
language plpgsql
as $$
begin
    if new.content_tsv is null then
        new.content_tsv := to_tsvector('simple', unaccent(coalesce(new.content_text, '')));
    end if;
    return new;
end;
$$;

drop trigger if exists trg_content_fts_update on indexing.content;
create trigger trg_content_fts_update
    before insert or update of content_text on indexing.content
    for each row execute function indexing.idx_content_fts_update();

-- ----------------------------------------------------------------------------
-- Legacy indexes remain for old rows during migration.
-- ----------------------------------------------------------------------------
create index if not exists idx_content_fts_gin
    on indexing.content using gin (content_tsv);

create index if not exists idx_content_trgm_gin
    on indexing.content using gin (content_text gin_trgm_ops);

-- The API connects as the datastore role. Fresh installs must receive the
-- same privileges as upgrade migrations, otherwise indexing fails at runtime
-- with "permission denied for schema indexing".
grant usage on schema indexing to sgrn_datastore;
grant select, insert, update, delete on all tables in schema indexing to sgrn_datastore;
grant usage, select, update on all sequences in schema indexing to sgrn_datastore;
revoke all privileges on all tables in schema indexing from public;

