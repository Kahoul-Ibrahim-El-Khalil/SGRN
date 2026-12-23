# E2E-1 follow-ups

- `demos/plant_slice/run.py`: connect the service-dependent phases (admin user
  provisioning, real uploads, indexing polling, simulation lifecycle, gateway
  ACL requests, and three-pass LLM scoring) once the platform endpoint and
  upload contract are finalized. The current `--check` intentionally performs
  only deterministic repository checks and fails honestly for `--llm` without
  a running platform.
- `sgrn/lib/datastore/tests/semantic-search-acl-test.cpp`: complete the
  PostgreSQL fixture integration after the local build has pgvector and the
  datastore database bootstrap API available; include the full actor matrix
  and HNSW/strict-ACL behavior measurement.
- Assumption to verify: pgvector HNSW may return too few candidates before the
  application ACL predicate removes unreadable rows. If the semantic ACL test
  demonstrates that behavior, evaluate PostgreSQL iterative index scans before
  changing query limits; no index-scan setting is changed by E2E-1.
- Reports currently remain local demo artifacts; uploading reports to the
  datastore is out of scope.
