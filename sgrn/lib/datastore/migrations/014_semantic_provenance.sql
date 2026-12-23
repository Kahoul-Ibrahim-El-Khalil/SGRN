-- 014_semantic_provenance.sql: make semantic indexing observable per document.
begin;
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
create index if not exists idx_documents_semantic_status on indexing.documents(semantic_status);
grant usage on schema indexing to sgrn_datastore;
grant select, insert, update, delete on all tables in schema indexing to sgrn_datastore;
commit;
