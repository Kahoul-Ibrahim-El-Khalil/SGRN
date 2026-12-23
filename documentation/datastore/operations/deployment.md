---
title: Production Deployment
description: Pointer to the current bundled SGRN deployment guide.
section: operations
audience:
  - operator
tags:
  - deployment
  - systemd
  - nginx
  - tls
order: 1
---

# Production Deployment

The datastore deployment is now part of the bundled SGRN platform. The
authoritative architecture, service graph, installation procedure, lifecycle
commands, backup requirements, and troubleshooting instructions are maintained
in [Platform architecture and deployment](../../../docs/platform/deployment.md).

The current model is:

- `sgrn` supervises the SGRN-managed service stack.
- PostgreSQL is the host-managed `postgresql.service`; there is no supported
  `SGRN-postgres.service`.
- Garage and Nginx are deployed from SGRN-generated configuration.
- `sgrn_datastore` and `gateway` remain separate native processes.
- Platform, prompt, and semantic-index services are optional Python/systemd
  components installed from the repository scripts.

Do not use older instructions referring to `--bootstrap`, `--verify`,
`SGRN-postgres.service`, or the former `~/.local/share/sgrn`-only workflow.
