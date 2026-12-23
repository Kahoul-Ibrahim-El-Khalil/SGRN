# SGRN Platform

SGRN is a family of independently deployable products that can also be
assembled into one plant-intelligence platform.

For the detailed source-to-runtime assembly model, see
[composition and deployment](composition.md). This page defines the product
boundaries and shared vocabulary; the deployment guide defines the current
operator workflow.

For the full component and data-flow description, see the
[system architecture reference](architecture.md).

The products are deliberately autonomous:

| Product   | Owns                                                                 | Can run without                |
| --------- | -------------------------------------------------------------------- | ------------------------------ |
| Gateway   | Protocol adapters, live telemetry, digital twin, commands            | Dashboard and datastore        |
| Datastore | Identity, organisations, documents, objects, indexing, search, audit | Gateway and dashboard          |
| Dashboard | Operator and administration experiences                              | Embedded or standalone hosting |
| Shell     | Automation, administration, replay, scripting and offline workflows  | Dashboard                      |
| Runtime   | Jobs, models, rules and deployment targets                           | A particular UI                |

Integration happens through versioned contracts, not by making one product
depend on another product's implementation.

## Platform resource model

The shared vocabulary is:

```text
organisation
  plant
    asset
      signal
    document
    maintenance record / work order / inspection
    dataset
    model
      deployment
        runtime_target
    workflow
      alert / incident
```

The existing SCL schema remains the source of truth for typed plant signals.
The platform resource model references those schemas; it does not replace
them with an independent set of byte offsets or protocol-specific models.

## Deployment modes

Every product supports one of these modes:

1. standalone: its local API and storage/configuration are sufficient for its
   primary use case;
2. connected: it consumes another product through the public contracts;
3. bundled: a platform manifest provisions several products together.

The current bundled implementation is the native `sgrn` supervisor and its
embedded assets; a standalone, versioned platform-manifest format is not yet
the deployment source of truth. Until that manifest is introduced, use
`docs/platform/deployment.md` as the authoritative service graph and treat the
resource vocabulary below as an integration model rather than a complete
public API schema.

An embedded dashboard is therefore a delivery mode, not a dependency. In the
bundled deployment, Nginx presents one authenticated namespace:
`/sgrn/prompt/`, `/sgrn/gateway/`, and `/sgrn/datastore/`. The service
processes and their build artifacts remain independently deployable behind
that platform boundary.

## Contract rules

- Resource identifiers are opaque strings and stable across products.
- Every resource belongs to an organisation and may reference a plant.
- API and event versions are explicit (`v1`, `v2`, ...).
- Events are append-oriented and carry a correlation ID.
- Telemetry is timestamped at the source and at ingestion when available.
- Commands require an actor, policy decision, target signal, and audit record.
- A product may ignore resource types it does not implement.
- No product imports another product's private database tables.

The current contract checks live in [`tests/contracts/`](../../tests/contracts/).
The broader contract/resource model described here is still being consolidated;
do not treat the roadmap vocabulary as a complete public schema yet.
