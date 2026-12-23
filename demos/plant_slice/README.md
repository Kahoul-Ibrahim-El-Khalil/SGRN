# Plant vertical slice

This demo proves the read-only path from two authenticated users through the
datastore, semantic index, prompt tools and gas-processing twin. It contains
synthetic documents only. It never executes a plant write.

Prerequisites: complete `sgrn install`, start the platform with `sgrn start`,
and fetch models with `sgrn models` (or configure an OpenAI-compatible provider
through `SGRN_PROMPT_LLM_*`). Run `python demos/plant_slice/run.py --check` for
deterministic local checks. Use `--llm` only with the platform, datastore,
Garage, semantic worker and gateway running. The optional output directory is
`--out DIR` and defaults to `demos/plant_slice/out/`.

The check writes `report.json` and `report.md` when live services are
available. Semantic indexing and model checks depend on PostgreSQL/pgvector,
Garage, Ollama or the configured hosted model and may be unavailable on a
minimal installation. The restricted document is a second-domain fixture and
must not be returned to Bob.

For the service-backed deterministic checks, start the platform and set
`SGRN_PLANT_SLICE_LIVE=1` before running `--check`. The runner uses the real
admin, sign-in, upload, indexing, prompt-health, semantic-search and gateway
read APIs. Endpoint overrides are available through
`SGRN_PLANT_SLICE_{PLATFORM,DATASTORE,PROMPT,GATEWAY}_URL`; Alice and Bob use
the seeded `production` and `maintenance` domains by default. `--llm` records
model-dependent results only when the semantic worker and model are available;
it never treats an unavailable model as a pass.
