-- Deduplicate extracted text by content hash while preserving document metadata.
create table if not exists indexing.content_blobs (
    content_sha512 varchar(88) primary key,
    object_id bigint not null unique references storage.objects(id) on delete restrict,
    content_text text not null default '',
    content_tsv tsvector,
    created_at timestamptz not null default now()
);
create or replace function indexing.idx_content_blob_fts_update()
returns trigger language plpgsql as $$
begin new.content_tsv := to_tsvector('english', coalesce(new.content_text, '')); return new; end;
$$;
drop trigger if exists trg_content_blob_fts_update on indexing.content_blobs;
create trigger trg_content_blob_fts_update before insert or update of content_text
on indexing.content_blobs for each row execute function indexing.idx_content_blob_fts_update();
create index if not exists idx_content_blob_fts_gin on indexing.content_blobs using gin (content_tsv);
create index if not exists idx_content_blob_trgm_gin on indexing.content_blobs using gin (content_text gin_trgm_ops);
alter table indexing.content add column if not exists text_blob_sha512 varchar(88);
alter table indexing.content_blobs add column if not exists object_id bigint;
do $$ begin
    if not exists (select 1 from pg_constraint where conname = 'content_text_blob_fk') then
        alter table indexing.content add constraint content_text_blob_fk
            foreign key (text_blob_sha512) references indexing.content_blobs(content_sha512);
    end if;
end $$;
grant select, insert, update, delete on indexing.content_blobs to sgrn_datastore;
create table if not exists indexing.jobs (
    id bigint generated always as identity primary key,
    job_type text not null, file_id bigint references storage.files(id) on delete cascade,
    status text not null default 'pending', attempts int not null default 0,
    available_at timestamptz not null default now(), locked_at timestamptz,
    locked_by text, last_error text, created_at timestamptz not null default now(), completed_at timestamptz
);
create index if not exists idx_indexing_jobs_ready on indexing.jobs(status, available_at, id);
grant select, insert, update, delete on indexing.jobs to sgrn_datastore;
