-- ============================================================================
-- 011_indexing_schema.sql
-- Idempotent migration introducing the `indexing` schema, tables, FTS/trigram
-- indexes, `indexing.document_details` view, and `sgrn_datastore` role grants.
-- ============================================================================

begin;

create schema if not exists indexing;
create extension if not exists pg_trgm;

alter table if exists core.user_domain_permissions
    add column if not exists can_index boolean default false,
    add column if not exists can_search boolean default true;

create table if not exists indexing.documents (
    id                          bigint generated always as identity primary key,
    organisation                text not null,
    domain                      text not null default 'default',
    file_id                     bigint not null
        references storage.files (id) on delete cascade,
    full_path                   text not null,
    blob_sha512                 varchar(88) not null default '',
    mime_type                   text,
    extension                   text,
    size_bytes                  bigint not null default 0,
    original_size               bigint not null default 0,
    extraction_status           text not null default 'pending'
        check (extraction_status in ('pending', 'extracted', 'failed', 'superseded')),
    extraction_error            text,
    extractor_version           text,
    extracted_at                timestamptz,
    structure                   jsonb not null default '{}',
    permission_state            text not null default 'denied'
        check (permission_state in ('allowed', 'denied')),
    created_at                  timestamptz not null default now(),
    updated_at                  timestamptz not null default now(),
    constraint idx_doc_org_domain_unique unique (organisation, domain, file_id)
);

-- Documents may be personal (no organisation) — organisation is nullable.
alter table indexing.documents alter column organisation drop not null;

-- Organisation/domain must reference existing core rows when present.
alter table indexing.documents
    drop constraint if exists fk_idx_doc_organisation,
    drop constraint if exists fk_idx_doc_domain;
alter table indexing.documents
    add constraint fk_idx_doc_organisation
        foreign key (organisation) references core.organisations (name)
        on update cascade on delete cascade,
    add constraint fk_idx_doc_domain
        foreign key (organisation, domain) references core.domains (organisation, name)
        on update cascade on delete cascade;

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

create table if not exists indexing.content (
    document_id                 bigint primary key
        references indexing.documents (id) on delete cascade,
    content_sha512              varchar(88) not null default '',
    content_text                text not null default '',
    content_tsv                 tsvector,
    format_hint                 text,
    extracted_at                timestamptz,
    extractor_ver               text
);

create or replace function indexing.idx_content_fts_update()
returns trigger
language plpgsql
as $$
begin
    new.content_tsv := to_tsvector('english', coalesce(new.content_text, ''));
    return new;
end;
$$;

drop trigger if exists trg_content_fts_update on indexing.content;
create trigger trg_content_fts_update
    before insert or update of content_text on indexing.content
    for each row execute function indexing.idx_content_fts_update();

create index if not exists idx_content_fts_gin
    on indexing.content using gin (content_tsv);

create index if not exists idx_content_trgm_gin
    on indexing.content using gin (content_text gin_trgm_ops);

create or replace view indexing.document_details as
select
    d.id,
    d.organisation,
    d.domain,
    d.file_id,
    d.full_path,
    d.mime_type,
    d.extension,
    d.size_bytes,
    d.original_size,
    d.extraction_status,
    d.extraction_error,
    d.extractor_version,
    d.extracted_at,
    d.structure,
    d.created_at,
    d.updated_at,
    c.content_sha512,
    c.content_text,
    c.content_tsv,
    c.format_hint,
    c.extracted_at as content_extracted_at,
    case
        when exists (
            select 1 from core.user_domain_permissions p
            where p.organisation = d.organisation
              and p.domain       = d.domain
              and p.can_read     = true
        ) then 'allowed'
        when current_setting('app.scope', true) = 'organisation' then 'allowed'
        when current_setting('app.scope', true) = 'domain'
             and exists (
                 select 1 from core.domains dom
                 where dom.organisation = d.organisation
                   and dom.name         = d.domain
             ) then 'allowed'
        else 'denied'
    end as permission_state
from indexing.documents d
join indexing.content c on c.document_id = d.id
where d.extraction_status in ('extracted', 'superseded');

grant usage on schema indexing to sgrn_datastore;
grant select, insert, update, delete on all tables in schema indexing to sgrn_datastore;
grant usage, select, update on all sequences in schema indexing to sgrn_datastore;
grant select on indexing.document_details to sgrn_datastore;
revoke all privileges on all tables in schema indexing from public;

commit;
