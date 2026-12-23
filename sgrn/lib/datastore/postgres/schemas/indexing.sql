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
-- Optional semantic layer. The datastore owns vectors and ACL metadata, while
-- the chunk bodies remain in Garage. Install the pgvector package before
-- applying this schema (the deployment guide documents the prerequisite).
create extension if not exists vector;

-- ----------------------------------------------------------------------------
-- 1. documents table — one row per indexed file, tenant-scoped
-- ----------------------------------------------------------------------------
create table if not exists indexing.documents (
    id                          bigint generated always as identity primary key,

    -- Personal files may not have an organisation owner; authorization is based on
    -- the current storage.files owner and the hydrated session context.
    organisation                text,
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
    -- Index cost meters (see section 4): billing view / physical-attributed view.
    index_virtual_bytes         bigint not null default 0,
    index_real_bytes            bigint not null default 0,

    -- Extraction lifecycle state
    extraction_status           text not null default 'pending'
        check (extraction_status in ('pending', 'extracted', 'failed', 'superseded')),
    extraction_error            text,
    extractor_version           text,                      -- which version produced this result
    extracted_at                timestamptz,               -- when extraction completed

    -- Semantic indexing is a separate, asynchronous derived artifact.  Keep
    -- its provenance on the document so a search result can say exactly what
    -- happened instead of treating extracted text as semantic readiness.
    semantic_status             text not null default 'pending'
        check (semantic_status in ('pending', 'indexed', 'failed', 'not_requested')),
    semantic_error              text,
    semantic_indexer_version    text,
    semantic_chunker            text,
    semantic_embedding_model    text,
    semantic_chunk_count        integer not null default 0,
    semantic_indexed_at         timestamptz,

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

-- Idempotent for existing databases where organisation was created NOT NULL.
do $$ begin
  alter table indexing.documents alter column organisation drop not null;
exception when others then null; end $$;

-- Converge databases created before semantic provenance was introduced.
alter table indexing.documents add column if not exists semantic_status text not null default 'pending';
alter table indexing.documents add column if not exists semantic_error text;
alter table indexing.documents add column if not exists semantic_indexer_version text;
alter table indexing.documents add column if not exists semantic_chunker text;
alter table indexing.documents add column if not exists semantic_embedding_model text;
alter table indexing.documents add column if not exists semantic_chunk_count integer not null default 0;
alter table indexing.documents add column if not exists semantic_indexed_at timestamptz;
alter table indexing.documents drop constraint if exists documents_semantic_status_check;
alter table indexing.documents add constraint documents_semantic_status_check
    check (semantic_status in ('pending', 'indexed', 'failed', 'not_requested'));

-- Helpful indexes for lifecycle & file lookups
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
    text_bytes bigint not null default 0,  -- logical extracted-text bytes
    tsv_bytes bigint not null default 0,   -- tsvector bytes
    created_at timestamptz not null default now()
);

create or replace function indexing.idx_content_blob_fts_update ()
returns trigger language plpgsql as $$
begin
    if new.content_tsv is null then
        new.content_tsv := to_tsvector('simple', unaccent(coalesce(new.content_text, '')));
    end if;
    new.text_bytes := coalesce(
        nullif(octet_length(new.content_text), 0),
        (select o.original_size from storage.objects o where o.id = new.object_id),
        0);
    new.tsv_bytes := coalesce(pg_column_size(new.content_tsv), 0);
    return new;
end;
$$;
drop trigger if exists trg_content_blob_fts_update on indexing.content_blobs;
create trigger trg_content_blob_fts_update before insert or update of content_text
    on indexing.content_blobs for each row execute function indexing.idx_content_blob_fts_update();
create index if not exists idx_content_blob_fts_gin on indexing.content_blobs using gin (content_tsv);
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

-- ----------------------------------------------------------------------------
-- 3b. Semantic chunks — vectors in PostgreSQL, bodies in Garage
-- ----------------------------------------------------------------------------
-- One packed, compressed Garage object may contain all chunks for a document
-- version. object_key identifies that object; chunk_index identifies the
-- member inside it. No chunk body is duplicated in PostgreSQL.
create table if not exists indexing.semantic_chunks (
    id              bigint generated always as identity primary key,
    document_id     bigint not null references indexing.documents(id) on delete cascade,
    file_id         bigint not null references storage.files(id) on delete cascade,
    chunk_index     integer not null,
    object_id       bigint not null references storage.objects(id) on delete restrict,
    object_bucket   text not null,
    object_key      text not null,
    content_hash    text not null,
    embedding_model text not null,
    embedding       vector(1024) not null,
    created_at      timestamptz not null default now(),
    unique(document_id, chunk_index, content_hash, embedding_model)
);

create index if not exists idx_semantic_chunks_file on indexing.semantic_chunks(file_id);
create index if not exists idx_semantic_chunks_document on indexing.semantic_chunks(document_id);
-- The index is valid for the configured embedding dimension. If a deployment
-- changes embedding models/dimensions, it must rebuild this index.
create index if not exists idx_semantic_chunks_embedding_hnsw
    on indexing.semantic_chunks using hnsw (embedding vector_cosine_ops);

-- Semantic chunk objects participate in the same lifetime rules as extracted
-- content blobs. They must not be collected while a chunk row references them.
create or replace function storage.delete_object_if_unreferenced (p_object_id bigint)
returns void language plpgsql as $$
begin
  if p_object_id is null then return; end if;
  if not exists (select 1 from storage.file_objects where object_id = p_object_id)
     and not exists (select 1 from storage.version_objects where object_id = p_object_id)
     and not exists (select 1 from storage.file_deltas where object_id = p_object_id)
     and not exists (select 1 from indexing.content_blobs where object_id = p_object_id)
     and not exists (select 1 from indexing.semantic_chunks where object_id = p_object_id) then
    delete from storage.objects where id = p_object_id;
  end if;
end;
$$;

-- ----------------------------------------------------------------------------
-- 4. Index cost meters (text + index weight) and extracted-text blob cleanup
--
-- Three size layers already exist for files (see storage.get_file_sizes):
--   virtual  = sum(objects.original_size) per referencing file (dedup-blind,
--              what the customer is billed on),
--   real     = sum(objects.size) (compressed bytes),
-- and each indexing.documents row copies size_bytes / original_size.
-- The index of a document is metered with the same philosophy:
--   index_virtual_bytes  billing view, dedup-blind: every document pays the
--                        full text + tsvector + modeled GIN weight even when
--                        the extracted-text blob is shared between documents;
--   index_real_bytes     physical bytes attributed to the document: the Garage
--                        text object + the Postgres text copy + tsvector +
--                        modeled GIN weight (company-cost view, may exceed
--                        virtual because the text is stored twice).
-- The truly physical, once-per-blob truth lives in indexing.content_blobs
-- (object_id -> storage.objects.size, text_bytes, tsv_bytes), so
--   dedup savings = sum(document index_virtual_bytes) - sum(distinct blob bytes).
-- The meters are kept SEPARATE from total_virtual_size / total_real_size so
-- existing storage dashboards and pricing keep their meaning; the single
-- customer-facing storage_limit is enforced against file bytes + index bytes.
-- ----------------------------------------------------------------------------
create table if not exists indexing.cost_model (
    id           boolean primary key default true check (id),
    -- modeled GIN bytes per byte of extracted text; refreshed from the real
    -- index footprint by indexing.refresh_cost_model() once enough data exists.
    gin_ratio    numeric not null default 1.0 check (gin_ratio >= 0),
    refreshed_at timestamptz
);
insert into indexing.cost_model (id) values (true) on conflict (id) do nothing;

create or replace function indexing.refresh_cost_model () returns numeric language plpgsql as $$
declare
  v_text  bigint;
  v_ratio numeric;
begin
  select coalesce(sum(text_bytes), 0) into v_text from indexing.content_blobs;
  -- tiny tables are dominated by btree/page overhead: keep the previous ratio
  if v_text < 1048576 then
    select gin_ratio into v_ratio from indexing.cost_model;
    return v_ratio;
  end if;
  v_ratio := round(pg_indexes_size('indexing.content_blobs'::regclass)::numeric / v_text, 4);
  update indexing.cost_model set gin_ratio = v_ratio, refreshed_at = now();
  perform indexing.reprice_all_documents();
  return v_ratio;
end;
$$;

-- Reprice every extracted document after gin_ratio changes.  The document
-- update trigger refreshes owner totals and applies the normal quota gates;
-- if the new ratio would put a tenant over quota, the whole transaction is
-- rejected and the previous model remains in place.
create or replace function indexing.reprice_all_documents () returns void language plpgsql as $$
begin
  update indexing.documents d
  set index_virtual_bytes = cst.virtual_bytes,
      index_real_bytes = cst.real_bytes
  from indexing.content c
  cross join lateral indexing.blob_index_cost(c.text_blob_sha512) cst
  where c.document_id = d.id
    and d.extraction_status = 'extracted';
end;
$$;

-- Repair denormalized meters from the source documents.  This is idempotent
-- and is intended for deployment checks or scheduled reconciliation jobs.
create or replace function indexing.reconcile_index_usage () returns void language plpgsql as $$
begin
  update core.users u
  set total_index_virtual_size = coalesce((select sum(d.index_virtual_bytes)
      from indexing.documents d where d.owner_user_id = u.id and d.extraction_status = 'extracted'), 0),
      total_index_real_size = coalesce((select sum(d.index_real_bytes)
      from indexing.documents d where d.owner_user_id = u.id and d.extraction_status = 'extracted'), 0);

  update core.automated_services a
  set total_index_virtual_size = coalesce((select sum(d.index_virtual_bytes)
      from indexing.documents d where d.owner_service_id = a.id and d.extraction_status = 'extracted'), 0),
      total_index_real_size = coalesce((select sum(d.index_real_bytes)
      from indexing.documents d where d.owner_service_id = a.id and d.extraction_status = 'extracted'), 0);

  update core.organisations o
  set total_index_virtual_size = coalesce((select sum(d.index_virtual_bytes)
      from indexing.documents d where d.organisation = o.name and d.extraction_status = 'extracted'), 0),
      total_index_real_size = coalesce((select sum(d.index_real_bytes)
      from indexing.documents d where d.organisation = o.name and d.extraction_status = 'extracted'), 0);
end;
$$;

-- Weight of one extracted-text blob as seen by ONE document (see header).
create or replace function indexing.blob_index_cost (
  p_blob_sha512 text,
  out virtual_bytes bigint,
  out real_bytes bigint
) language plpgsql stable as $$
declare
  v_text  bigint;
  v_tsv   bigint;
  v_obj   bigint;
  v_ratio numeric;
  v_gin   bigint;
begin
  select b.text_bytes, b.tsv_bytes, coalesce(o.size, b.text_bytes)
    into v_text, v_tsv, v_obj
  from indexing.content_blobs b
  left join storage.objects o on o.id = b.object_id
  where b.content_sha512 = p_blob_sha512;

  if not found then
    virtual_bytes := 0;
    real_bytes := 0;
    return;
  end if;

  select gin_ratio into v_ratio from indexing.cost_model;
  v_gin := round(v_text * coalesce(v_ratio, 1.0))::bigint;
  virtual_bytes := v_text + v_tsv + v_gin;
  real_bytes := v_obj + v_text + v_tsv + v_gin;
end;
$$;

-- BEFORE: price the document when (re)extracted; zero it when it stops being
-- an extracted document (failed / pending / superseded).
create or replace function indexing.fill_document_index_cost () returns trigger language plpgsql as $$
declare
  v_blob text;
begin
  new.index_virtual_bytes := 0;
  new.index_real_bytes := 0;
  if new.extraction_status = 'extracted' then
    select c.text_blob_sha512 into v_blob from indexing.content c where c.document_id = new.id;
    if v_blob is not null then
      select virtual_bytes, real_bytes into new.index_virtual_bytes, new.index_real_bytes
        from indexing.blob_index_cost(v_blob);
    end if;
  end if;
  return new;
end;
$$;

drop trigger if exists trg_document_index_cost on indexing.documents;
create trigger trg_document_index_cost
before insert or update of extraction_status on indexing.documents
for each row execute function indexing.fill_document_index_cost ();

-- Content is written asynchronously after the document row is created.  Keep
-- the document meter synchronized when that association changes, rather than
-- relying on a later extraction-status transition.
create or replace function indexing.refresh_document_index_cost (p_document_id bigint)
returns void language sql as $$
  update indexing.documents d
  set index_virtual_bytes = case when d.extraction_status = 'extracted'
                                 then coalesce(cst.virtual_bytes, 0) else 0 end,
      index_real_bytes = case when d.extraction_status = 'extracted'
                              then coalesce(cst.real_bytes, 0) else 0 end
  from lateral (
      select virtual_bytes, real_bytes
      from indexing.blob_index_cost((select c.text_blob_sha512
                                     from indexing.content c
                                     where c.document_id = p_document_id))
  ) cst
  where d.id = p_document_id;
$$;

create or replace function indexing.refresh_documents_for_blob () returns trigger language plpgsql as $$
begin
  update indexing.documents d
  set index_virtual_bytes = cst.virtual_bytes,
      index_real_bytes = cst.real_bytes
  from indexing.content c
  cross join lateral indexing.blob_index_cost(new.content_sha512) cst
  where c.document_id = d.id
    and c.text_blob_sha512 = new.content_sha512
    and d.extraction_status = 'extracted';
  return new;
end;
$$;

drop trigger if exists trg_refresh_documents_for_blob on indexing.content_blobs;
create trigger trg_refresh_documents_for_blob
after insert or update of content_text, content_tsv, object_id, text_bytes, tsv_bytes
on indexing.content_blobs for each row execute function indexing.refresh_documents_for_blob();

create or replace function indexing.refresh_document_for_content () returns trigger language plpgsql as $$
begin
  perform indexing.refresh_document_index_cost(new.document_id);
  return new;
end;
$$;

drop trigger if exists trg_refresh_document_for_content on indexing.content;
create trigger trg_refresh_document_for_content
after insert or update of text_blob_sha512, content_text
on indexing.content for each row execute function indexing.refresh_document_for_content();

create index if not exists idx_doc_owner_user_extracted
    on indexing.documents (owner_user_id) where extraction_status = 'extracted';
create index if not exists idx_doc_owner_service_extracted
    on indexing.documents (owner_service_id) where extraction_status = 'extracted';
create index if not exists idx_doc_org_extracted
    on indexing.documents (organisation) where extraction_status = 'extracted';
create index if not exists idx_doc_domain_extracted
    on indexing.documents (domain_id) where extraction_status = 'extracted';

-- Roll the per-document weights up to the owner rows (idempotent, from scratch).
create or replace function indexing.recompute_index_usage (
  p_user_id int,
  p_service_id int,
  p_org text
) returns void language plpgsql as $$
begin
  if p_user_id is not null then
    update core.users u
    set total_index_virtual_size = coalesce((
          select sum(d.index_virtual_bytes) from indexing.documents d
          where d.owner_user_id = p_user_id and d.extraction_status = 'extracted'), 0),
        total_index_real_size = coalesce((
          select sum(d.index_real_bytes) from indexing.documents d
          where d.owner_user_id = p_user_id and d.extraction_status = 'extracted'), 0)
    where u.id = p_user_id;
  end if;
  if p_service_id is not null then
    update core.automated_services a
    set total_index_virtual_size = coalesce((
          select sum(d.index_virtual_bytes) from indexing.documents d
          where d.owner_service_id = p_service_id and d.extraction_status = 'extracted'), 0),
        total_index_real_size = coalesce((
          select sum(d.index_real_bytes) from indexing.documents d
          where d.owner_service_id = p_service_id and d.extraction_status = 'extracted'), 0)
    where a.id = p_service_id;
  end if;
  if p_org is not null then
    update core.organisations o
    set total_index_virtual_size = coalesce((
          select sum(d.index_virtual_bytes) from indexing.documents d
          where d.organisation = p_org and d.extraction_status = 'extracted'), 0),
        total_index_real_size = coalesce((
          select sum(d.index_real_bytes) from indexing.documents d
          where d.organisation = p_org and d.extraction_status = 'extracted'), 0)
    where o.name = p_org;
  end if;
end;
$$;

-- Live index usage of a domain namespace (mirrors storage.domain_usage).
create or replace function indexing.domain_index_usage (p_domain_id int)
returns table (virtual_size bigint, real_size bigint)
language sql stable as $$
  select coalesce(sum(d.index_virtual_bytes), 0)::bigint,
         coalesce(sum(d.index_real_bytes), 0)::bigint
  from indexing.documents d
  where d.domain_id = p_domain_id and d.extraction_status = 'extracted'
$$;

-- AFTER: refresh meters of every owner touched, then gate. The gate compares
-- file bytes + index bytes with the same storage_limit that file uploads use
-- (see storage.apply_object_owner_usage); it only fires when the document's
-- index weight grew, so re-saving or moving a document never trips it.
create or replace function indexing.apply_document_index_usage () returns trigger language plpgsql as $$
declare
  v_usage bigint;
  v_limit bigint;
begin
  if tg_op <> 'INSERT' then
    perform indexing.recompute_index_usage(old.owner_user_id, old.owner_service_id, old.organisation);
  end if;
  if tg_op = 'DELETE' then
    return old;
  end if;
  if tg_op = 'INSERT'
     or (old.owner_user_id, old.owner_service_id, old.organisation)
        is distinct from (new.owner_user_id, new.owner_service_id, new.organisation) then
    perform indexing.recompute_index_usage(new.owner_user_id, new.owner_service_id, new.organisation);
  end if;

  if new.extraction_status <> 'extracted' or new.index_virtual_bytes <= 0 then
    return new;
  end if;
  if tg_op = 'UPDATE' and old.extraction_status = 'extracted'
     and new.index_virtual_bytes <= old.index_virtual_bytes then
    return new;
  end if;

  if new.owner_user_id is not null then
    select coalesce(total_virtual_size, 0) + coalesce(total_index_virtual_size, 0), storage_limit
      into v_usage, v_limit from core.users where id = new.owner_user_id for update;
    if v_limit is not null and coalesce(v_usage, 0) > v_limit then
      raise exception 'Actor storage quota exceeded'
        using errcode = '55P03',
              detail  = format('Actor limit: %s, Current: %s (index bytes included)', v_limit, coalesce(v_usage, 0));
    end if;
  elsif new.owner_service_id is not null then
    select coalesce(total_virtual_size, 0) + coalesce(total_index_virtual_size, 0), storage_limit
      into v_usage, v_limit from core.automated_services where id = new.owner_service_id for update;
    if v_limit is not null and coalesce(v_usage, 0) > v_limit then
      raise exception 'Actor storage quota exceeded'
        using errcode = '55P03',
              detail  = format('Actor limit: %s, Current: %s (index bytes included)', v_limit, coalesce(v_usage, 0));
    end if;
  end if;

  if new.organisation is not null then
    select coalesce(total_virtual_size, 0) + coalesce(total_index_virtual_size, 0), storage_limit
      into v_usage, v_limit from core.organisations where name = new.organisation for update;
    if v_limit is not null and coalesce(v_usage, 0) > v_limit then
      raise exception 'Organisation storage quota exceeded'
        using errcode = '55P03',
              detail  = format('Organisation: %s, Org limit: %s, Org current: %s (index bytes included)',
                               new.organisation, v_limit, coalesce(v_usage, 0));
    end if;
  end if;

  if new.domain_id is not null then
    select storage_limit into v_limit from core.domains where id = new.domain_id for update;
    if v_limit is not null then
      select u.virtual_size + coalesce((select i.virtual_size from indexing.domain_index_usage(new.domain_id) i), 0)
        into v_usage from storage.domain_usage(new.domain_id) u;
      if coalesce(v_usage, 0) > v_limit then
        raise exception 'Domain storage quota exceeded'
          using errcode = '55P03',
                detail  = format('Domain limit: %s, Current: %s (index bytes included)', v_limit, coalesce(v_usage, 0));
      end if;
    end if;
  end if;

  return new;
end;
$$;

drop trigger if exists trg_document_index_usage on indexing.documents;
create trigger trg_document_index_usage
after insert
   or update of extraction_status, index_virtual_bytes, index_real_bytes,
                owner_user_id, owner_service_id, organisation, domain_id
   or delete
on indexing.documents
for each row execute function indexing.apply_document_index_usage ();

-- Cleanup: when a text blob is garbage-collected, its storage.objects row must
-- go with it. delete_object_if_unreferenced() deliberately keeps objects that
-- are still referenced by content_blobs, so it only succeeds once this row is
-- gone - which is exactly when this AFTER DELETE trigger calls it. Without it
-- the object row (and therefore the Garage object, which the orphan GC treats
-- as referenced) leaked forever.
create or replace function indexing.cleanup_blob_object () returns trigger language plpgsql as $$
begin
  perform storage.delete_object_if_unreferenced(old.object_id);
  return old;
end;
$$;

drop trigger if exists trg_cleanup_blob_object on indexing.content_blobs;
create trigger trg_cleanup_blob_object
after delete on indexing.content_blobs
for each row execute function indexing.cleanup_blob_object ();

-- The API connects as the datastore role. Fresh installs must receive the
-- same privileges as upgrade migrations, otherwise indexing fails at runtime
-- with "permission denied for schema indexing".
grant usage on schema indexing to sgrn_datastore;
grant select, insert, update, delete on all tables in schema indexing to sgrn_datastore;
grant usage, select, update on all sequences in schema indexing to sgrn_datastore;
revoke all privileges on all tables in schema indexing from public;

