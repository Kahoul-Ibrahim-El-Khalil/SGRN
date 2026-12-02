---
title: Production Deployment
description: Systemd services, Nginx reverse proxy, TLS, PostgreSQL, Garage S3, and network ports.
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

A standard single-node SGRN Datastore deployment consists of four coordinated systemd units (shipped under `sgrn/lib/datastore/configs/systemd/`):

1. `SGRN-postgres.service`: PostgreSQL 15+ database server.
2. `SGRN-garage.service`: Garage S3-compatible object store (`garage.toml`).
3. `SGRN-datastore.service`: `sgrn_datastore` C++23 backend + embedded React dashboard.
4. `SGRN-nginx.service`: Nginx TLS termination and reverse proxy.

## Network Ports

| Service          | Default Port                 | Exposure             | Purpose                                                       |
| :--------------- | :--------------------------- | :------------------- | :------------------------------------------------------------ |
| Nginx (HTTPS)    | `443` (or `80`)              | External             | TLS termination; proxies `/datastore` and `/api/v1/`          |
| `sgrn_datastore` | `5000` (prod) / `5001` (dev) | Localhost / Internal | Drogon HTTP server                                            |
| PostgreSQL       | `5432` (or Unix socket)      | Localhost            | Metadata, auth, quotas, audit, FTS index                      |
| Garage S3        | `3900` (S3), `3903` (Admin)  | Localhost            | Object storage & admin UI (proxied at `/api/v1/admin/garage`) |

## Bootstrap & Verification

```bash
# Install default configs and systemd units, then initialize DB (fresh host only!)
sgrn_datastore --bootstrap --config /etc/sgrn/sgrn.json

# Verify DB connectivity, schema, and Garage S3 bucket access
sgrn_datastore --verify --config /etc/sgrn/sgrn.json

# Start and enable services
sudo systemctl enable --now SGRN-postgres SGRN-garage SGRN-datastore SGRN-nginx
```

> [!WARNING]
> Do not expose Garage S3 (`3900`), Garage Admin (`3903`), PostgreSQL (`5432`), or the unencrypted `sgrn_datastore` port (`5000`) directly to untrusted networks. Terminate TLS at Nginx.
