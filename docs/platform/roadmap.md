# Platform consolidation roadmap

## Phase 1: contract spine

- Keep SCL as the typed signal/schema authority.
- Adopt the resource and event envelopes proposed by the platform contract model.
- Generate C++, TypeScript, and Python bindings from the contracts once the
  top-level contract package is established.
- Add contract validation to CI.

## Phase 2: independent products

- Give gateway, datastore, dashboard, shell, and runtime separate release
  manifests and health endpoints.
- Document standalone configuration for each product.
- Make every cross-product integration use a public API, event, or client
  library instead of private tables or headers.

## Phase 3: platform assembly

- Add a bundle manifest that selects products and their endpoints.
- Add service discovery, shared identity configuration, and event routing.
- Let dashboards register pages against resource types and capabilities.

## Phase 4: intelligence lifecycle

- Register datasets and models as first-class resources.
- Deploy models to central or edge runtime targets.
- Connect telemetry, inference, rules, alerts, incidents, and operator
  acknowledgement.
- Require policy validation and audit records for plant commands.

## Definition of done

The platform is complete when a user can define a plant from SCL, connect a
gateway, upload and index its documentation, register a model, deploy it to a
runtime target, observe predictions in a dashboard, and execute an audited
approved action—while each product can still be installed and used alone.
