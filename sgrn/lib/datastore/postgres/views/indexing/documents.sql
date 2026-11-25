-- ----------------------------------------------------------------------------
-- indexing.document_details — searchable view of extracted documents
-- ----------------------------------------------------------------------------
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
    b.content_text as content_text,
    b.content_tsv as content_tsv,
    c.text_blob_sha512,
    c.format_hint,
    c.extracted_at as content_extracted_at,

    'unknown'::text as permission_state
from indexing.documents d
join indexing.content c on c.document_id = d.id
join indexing.content_blobs b on b.content_sha512 = c.text_blob_sha512
where d.extraction_status in ('extracted', 'superseded');

grant select on indexing.document_details to sgrn_datastore;
