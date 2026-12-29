# SGRN Documentation Map

SGRN keeps two documentation trees:

- **`docs/`** — platform design, identity/security specs, and operator runbooks.
- **`documentation/`** — build guides, datastore reference manuals, API specs, and SDK docs.

## Quick Links

### Platform & Operations (`docs/platform/`)

- [Platform Overview](platform/README.md)
- [Architecture](platform/architecture.md)
- [Composition](platform/composition.md)
- [Deployment](platform/deployment.md)
- [Dashboard Operations Runbook](platform/operations.md) — service controls, gateway `ExecReload`/SIGHUP, Ollama lifecycle, log viewers, and deployment journal.
- [Maintenance Intelligence](platform/maintenance.md)
- [Roadmap](platform/roadmap.md)

### Security & Governance (`docs/`)

- [Identity Model](identity.md)
- [Authorization Matrix](authz-matrix.md)
- [Encryption](encryption.md)
- [Admin Route Audit](admin-route-audit.md)
- [Hardening Progress](hardening/PROGRESS.md)

### Build, Web UIs & Datastore (`documentation/` & `sgrn/web/`)

- [Build Guide](../documentation/BUILD.md)
- [Subprojects](../documentation/build/subprojects.md)
- [Embedded Web UIs](../sgrn/web/README.md)
- [Datastore Documentation](../documentation/datastore/README.md)
- [Datastore API Reference](../documentation/datastore/api/README.md)
- [Datastore Operations](../documentation/datastore/operations/deployment.md)
