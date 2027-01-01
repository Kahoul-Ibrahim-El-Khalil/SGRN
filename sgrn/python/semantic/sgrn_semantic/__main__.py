from __future__ import annotations

import argparse
import base64
import hashlib
import json
import os
from pathlib import Path

import boto3
import psycopg
from langchain_ollama import OllamaEmbeddings
from langchain_text_splitters import RecursiveCharacterTextSplitter


def _vector(t_values: list[float]) -> str:
    return "[" + ",".join(format(float(value), ".9g") for value in t_values) + "]"


def main() -> int:
    parser = argparse.ArgumentParser(description="Materialize Garage-backed chunks and pgvector embeddings")
    parser.add_argument("--limit", type=int, default=int(os.getenv("SGRN_SEMANTIC_MAX_BATCH", "100")))
    parser.add_argument("--model", default=os.getenv("SGRN_SEMANTIC_EMBED_MODEL", "bge-m3"))
    parser.add_argument("--database-url", default=os.getenv("SGRN_SEMANTIC_DATABASE_URL", "postgresql://sgrn_datastore@127.0.0.1/sgrn"))
    parser.add_argument("--s3-endpoint", default=os.getenv("SGRN_SEMANTIC_S3_ENDPOINT", "http://127.0.0.1:3900"))
    parser.add_argument("--s3-bucket", default=os.getenv("SGRN_SEMANTIC_S3_BUCKET", "sgrn-uploads"))
    parser.add_argument("--s3-access-key", default=os.getenv("GARAGE_ACCESS_KEY", ""))
    parser.add_argument("--s3-secret-key", default=os.getenv("GARAGE_SECRET_KEY", ""))
    parser.add_argument("--chunk-size", type=int, default=1200)
    parser.add_argument("--chunk-overlap", type=int, default=150)
    args = parser.parse_args()

    embeddings = OllamaEmbeddings(model=args.model)
    chunker = f"recursive_character_text_splitter:{args.chunk_size}/{args.chunk_overlap}"
    indexer_version = "sgrn-semantic-index/0.2"
    splitter = RecursiveCharacterTextSplitter(chunk_size=args.chunk_size, chunk_overlap=args.chunk_overlap)
    s3 = boto3.client("s3", endpoint_url=args.s3_endpoint, aws_access_key_id=args.s3_access_key,
                      aws_secret_access_key=args.s3_secret_key, region_name="us-east-1")
    query = """
        SELECT d.id, d.file_id, o.bucket, o.key, b.content_sha512
        FROM indexing.documents d
        JOIN indexing.content c ON c.document_id = d.id
        JOIN indexing.content_blobs b ON b.content_sha512 = c.text_blob_sha512
        JOIN storage.objects o ON o.id = b.object_id
        WHERE d.extraction_status = 'extracted'
          AND (d.semantic_status IN ('pending', 'failed')
               OR d.semantic_embedding_model IS DISTINCT FROM %s
               OR d.semantic_chunker IS DISTINCT FROM %s)
        ORDER BY d.id
        LIMIT %s
    """
    processed = 0
    with psycopg.connect(args.database_url) as db:
        with db.cursor() as cur:
            # A model or chunker change automatically makes previously indexed
            # documents candidates. This is the reindex trigger: operators only
            # need to update the configured model and run `sgrn reindex`.
            cur.execute(query, (args.model, chunker, max(1, min(args.limit, 1000))))
            rows = cur.fetchall()
            for document_id, file_id, source_bucket, source_key, content_hash in rows:
                cur.execute("""UPDATE indexing.documents
                             SET semantic_status='pending', semantic_error=NULL,
                                 semantic_indexer_version=%s, semantic_chunker=%s,
                                 semantic_embedding_model=%s, updated_at=now()
                             WHERE id=%s""", (indexer_version, chunker, args.model, document_id))
                try:
                    # A retry or model change must not leave old vectors
                    # searchable beside the new provenance.
                    body = s3.get_object(Bucket=source_bucket, Key=source_key)["Body"].read().decode("utf-8", errors="replace")
                    chunks = splitter.split_text(body)
                    if not chunks:
                        cur.execute("""UPDATE indexing.documents SET semantic_status='indexed',
                                     semantic_chunk_count=0, semantic_indexed_at=now(), updated_at=now()
                                     WHERE id=%s""", (document_id,))
                        processed += 1
                        continue
                    vectors = embeddings.embed_documents(chunks)
                    dimensions = {len(vector) for vector in vectors}
                    if dimensions != {1024}:
                        raise ValueError(
                            f"embedding model {args.model!r} returned dimensions {sorted(dimensions)}; "
                            "the current semantic schema requires vector(1024)"
                        )
                    # Delete only after embedding succeeds and has a compatible
                    # dimension, so an unsupported model does not destroy the
                    # last usable index.
                    cur.execute("DELETE FROM indexing.semantic_chunks WHERE document_id=%s", (document_id,))
                    payload = json.dumps({"version": 1, "file_id": file_id, "chunker": chunker,
                                          "embedding_model": args.model,
                                          "chunks": [{"index": i, "text": text} for i, text in enumerate(chunks)]},
                                         ensure_ascii=False).encode("utf-8")
                    packed = payload
                    object_key = f"semantic-chunks/{file_id}/{hashlib.sha256(packed).hexdigest()}.json.gz"
                    s3.put_object(Bucket=args.s3_bucket, Key=object_key, Body=packed, ContentType="application/json")
                    packed_sha = base64.urlsafe_b64encode(hashlib.sha512(packed).digest()).decode("ascii")
                    original_size = len(payload)
                    cur.execute("SELECT storage.upsert_object(%s, %s, %s, %s, %s, 'GARAGE', false, NULL, NULL, 'single')",
                                (args.s3_bucket, object_key, len(packed), original_size, packed_sha))
                    object_id = cur.fetchone()[0]
                    for index, vector in enumerate(vectors):
                        cur.execute("""
                        INSERT INTO indexing.semantic_chunks
                          (document_id, file_id, chunk_index, object_id, object_bucket, object_key, content_hash, embedding_model, embedding)
                        VALUES (%s, %s, %s, %s, %s, %s, %s, %s, %s::vector)
                        ON CONFLICT (document_id, chunk_index, content_hash, embedding_model) DO UPDATE
                          SET object_id = excluded.object_id, object_bucket = excluded.object_bucket, object_key = excluded.object_key, embedding = excluded.embedding
                        """, (document_id, file_id, index, object_id, args.s3_bucket, object_key, content_hash, args.model, _vector(vector)))
                    cur.execute("""UPDATE indexing.documents SET semantic_status='indexed', semantic_error=NULL,
                                 semantic_chunk_count=%s, semantic_indexed_at=now(), updated_at=now()
                                 WHERE id=%s""", (len(chunks), document_id))
                    processed += 1
                except Exception as exc:
                    message = f"{type(exc).__name__}: {exc}"[:4000]
                    cur.execute("UPDATE indexing.documents SET semantic_status='failed', semantic_error=%s, updated_at=now() WHERE id=%s",
                                (message, document_id))
                    print(f"semantic indexing failed file_id={file_id}: {message}", flush=True)
        db.commit()
    print(f"semantic documents indexed: {processed}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
