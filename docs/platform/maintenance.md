# Maintenance intelligence

Maintenance reports, shift handovers, inspection sheets, work orders,
failure reports, operating procedures, and maintenance logs belong to the
same plant knowledge system as uploaded documents and telemetry.

Each maintenance item may have both a structured resource for filtering,
workflows, and analytics, and an indexed content representation for full-text
and semantic search. The source document remains immutable and auditable;
extracted text, tables, entities, and embeddings are derived data that can be
recreated.

A maintenance record should link to its asset, time window, symptoms, failure
mode, corrective actions, parts, measurements, technicians, and source
documents. This lets an operator search by question, asset, date, shift,
severity, status, failure mode, or related telemetry.

Search should combine structured filters, lexical search, and semantic
retrieval. AI answers must retain source references, timestamps, asset IDs,
and document sections so an operator can verify them. Retrieval must apply the
same organisation, plant, domain, and document permissions as ordinary search.

AI may summarise history, suggest likely causes, find procedures, and draft
maintenance plans. It must not silently create a work order or issue a plant
command. Those actions require an explicit workflow, policy check, actor
identity, and audit event.
