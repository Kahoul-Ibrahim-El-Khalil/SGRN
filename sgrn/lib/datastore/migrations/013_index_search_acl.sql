-- 013_index_search_acl.sql: converge upgraded databases with the fresh schema.
begin;
create schema if not exists indexing;
create extension if not exists pg_trgm;
create extension if not exists unaccent;

alter table core.domains add column if not exists index_mode text not null default 'opt_in';
alter table core.domains add column if not exists search_mode text not null default 'on';
alter table core.domains add column if not exists index_encrypted boolean not null default false;
alter table core.domains drop constraint if exists domains_index_mode_check;
alter table core.domains add constraint domains_index_mode_check check (index_mode in ('off','opt_in','on'));
alter table core.domains drop constraint if exists domains_search_mode_check;
alter table core.domains add constraint domains_search_mode_check check (search_mode in ('off','opt_in','on'));

alter table storage.files add column if not exists index_override text;
alter table storage.files add column if not exists search_override text;
alter table storage.directories add column if not exists index_override text;
alter table storage.directories add column if not exists search_override text;
alter table storage.files drop constraint if exists files_index_override_check;
alter table storage.files add constraint files_index_override_check check (index_override in ('allow','deny'));
alter table storage.files drop constraint if exists files_search_override_check;
alter table storage.files add constraint files_search_override_check check (search_override in ('allow','deny'));
alter table storage.directories drop constraint if exists directories_index_override_check;
alter table storage.directories add constraint directories_index_override_check check (index_override in ('allow','deny'));
alter table storage.directories drop constraint if exists directories_search_override_check;
alter table storage.directories add constraint directories_search_override_check check (search_override in ('allow','deny'));

create table if not exists core.index_acl (
    id bigint generated always as identity primary key,
    subject_type text not null check (subject_type in ('user','role','service')),
    subject_id bigint not null,
    organisation text not null,
    target_type text not null check (target_type in ('domain','directory','file')),
    target_id bigint not null,
    can_index boolean,
    can_search boolean,
    effect text not null default 'grant' check (effect in ('grant','deny')),
    granted_by bigint,
    created_at timestamptz not null default now(),
    unique (subject_type, subject_id, organisation, target_type, target_id)
);
create index if not exists idx_index_acl_target on core.index_acl (organisation, target_type, target_id);
create index if not exists idx_index_acl_subject on core.index_acl (subject_type, subject_id, organisation);

create or replace function core.index_effective(p_user_id bigint, p_file_id bigint, p_service_id bigint default null)
returns table(can_index boolean, can_search boolean, reason text)
language sql stable security definer set search_path = public, core, storage as $$
with recursive file_ctx as (
    select f.id, f.domain_id, f.directory_id, f.user_id, f.automated_service_id,
           coalesce(d.organisation, u.organisation, s.organisation) as organisation,
           coalesce(d.name, f.domain, u.domain, 'default') as domain,
           d.index_mode, d.search_mode, d.index_encrypted, f.is_encrypted,
           f.index_override, f.search_override
    from storage.files f
    left join core.domains d on d.id = f.domain_id
    left join core.users u on u.id = f.user_id
    left join core.automated_services s on s.id = f.automated_service_id
    where f.id = p_file_id
), dirs as (
    select x.id, x.parent_id, x.index_override, x.search_override from storage.directories x join file_ctx f on x.id=f.directory_id
    union all
    select x.id, x.parent_id, x.index_override, x.search_override from storage.directories x join dirs p on x.id=p.parent_id
), grants as (
    select a.can_index, a.can_search, a.effect, 1 as precedence from core.index_acl a join file_ctx f on a.organisation=f.organisation
      where ((a.subject_type='user' and a.subject_id=p_user_id) or (a.subject_type='service' and a.subject_id=coalesce(p_service_id,0)))
        and ((a.target_type='file' and a.target_id=f.id) or (a.target_type='domain' and a.target_id=f.domain_id)
             or (a.target_type='directory' and a.target_id in (select id from dirs)))
    union all select p.can_index, p.can_search, 'grant', 0 from core.user_domain_permissions p join file_ctx f on p.user_id=p_user_id and p.organisation=f.organisation and p.domain=f.domain
), decision as (
    select f.*, exists(select 1 from grants g where g.effect='deny' and (g.can_index is false or g.can_search is false)) as denied,
      coalesce((select g.can_index from grants g where g.can_index is not null order by g.precedence desc limit 1),
               case when f.index_override='deny' then false when f.index_override='allow' then true when f.index_mode='on' then true else false end) as idx,
      coalesce((select g.can_search from grants g where g.can_search is not null order by g.precedence desc limit 1),
               case when f.search_override='deny' then false when f.search_override='allow' then true when f.search_mode='off' then false else true end) as srch
    from file_ctx f
)
select (not denied and idx and not is_encrypted or not denied and idx and index_encrypted) and exists(select 1 from core.user_domain_permissions p where p.user_id=p_user_id and p.can_read and p.organisation=organisation and p.domain=domain) as can_index,
       (not denied and srch and not is_encrypted or not denied and srch and index_encrypted) and exists(select 1 from core.user_domain_permissions p where p.user_id=p_user_id and p.can_read and p.organisation=organisation and p.domain=domain) as can_search,
       case when denied then 'explicit deny' when idx then 'explicit/domain index allow' else 'domain default' end as reason from decision;
$$;

alter table core.user_domain_permissions alter column can_index drop not null;
alter table core.user_domain_permissions alter column can_search drop not null;
alter table core.user_domain_permissions alter column can_index set default false;
alter table core.user_domain_permissions alter column can_search set default true;

alter table indexing.jobs drop constraint if exists indexing_jobs_status_check;
alter table indexing.jobs add constraint indexing_jobs_status_check
    check (status in ('pending','running','completed','failed','cancelled'));
create unique index if not exists uq_indexing_jobs_file_pending on indexing.jobs(job_type, file_id)
    where status in ('pending','running');
alter table indexing.documents drop constraint if exists fk_idx_doc_domain;

create or replace function indexing.idx_content_blob_fts_update()
returns trigger language plpgsql as $$
begin
    if new.content_tsv is null then
        new.content_tsv := to_tsvector('simple', unaccent(coalesce(new.content_text, '')));
    end if;
    return new;
end; $$;
drop trigger if exists trg_content_blob_fts_update on indexing.content_blobs;
create trigger trg_content_blob_fts_update before insert or update of content_text
on indexing.content_blobs for each row execute function indexing.idx_content_blob_fts_update();
update indexing.content_blobs set content_tsv = to_tsvector('simple', unaccent(content_text))
where content_text <> '';
create index if not exists idx_content_blob_search_text_trgm_gin
    on indexing.content_blobs using gin ((left(content_text, 65536)) gin_trgm_ops);

create or replace view indexing.document_details as
select d.id, d.organisation, d.domain, d.file_id, d.full_path, d.mime_type,
       d.extension, d.size_bytes, d.original_size, d.extraction_status,
       d.extraction_error, d.extractor_version, d.extracted_at, d.structure,
       d.created_at, d.updated_at, c.content_sha512, b.content_text,
       b.content_tsv, c.text_blob_sha512, c.format_hint,
       c.extracted_at as content_extracted_at
from indexing.documents d
join indexing.content c on c.document_id = d.id
join indexing.content_blobs b on b.content_sha512 = c.text_blob_sha512
where d.extraction_status = 'extracted';

grant usage on schema indexing to sgrn_datastore;
grant select, insert, update, delete on all tables in schema indexing to sgrn_datastore;
grant usage, select, update on all sequences in schema indexing to sgrn_datastore;
commit;
