---
title: Troubleshooting
description: Diagnose and resolve common authentication, upload, database, and dashboard issues.
section: operations
audience:
  - operator
  - admin
tags:
  - troubleshooting
  - diagnostics
order: 6
---

# Troubleshooting

## Dashboard Shows 404 or Stale UI After Rebuild

- `sgrn_datastore` embeds the React dashboard at compile time in `web_assets.hpp`.
- Rebuild `sgrn_datastore` so `sgrn/web/datastore` is re-bundled and compressed into `web_assets.hpp`, then restart `SGRN-datastore.service`.

## `401 Unauthorized` on Valid-Looking User

- Check user status in **Admin → Users**: `invited` and `suspended` accounts are blocked from signing in.
- Check organisation status: suspending an organisation revokes all member sessions.
- Verify system clock / session TTL and check `journalctl -u SGRN-datastore`.

## Uploads Rejected (`400` / `403` / `413`)

- **Mixed-case domain**: Domain labels must be lower-case (`production.line1`, not `Production.Line1`).
- **Encryption policy**: Domain policy `required` rejects unencrypted uploads; `none` rejects `--encrypt` / `encrypt: true`.
- **Format veto**: Check `GET /api/v1/admin/storage/formats` for `is_allowed = false`.
- **Quota or file size**: Check `GET /api/v1/storage/info` (`max_file_size_mb`) and `GET /api/v1/admin/quotas`.

## `502 Bad Gateway` on Garage Operations

- Verify `SGRN-garage.service` is running and `s3.endpoint` / `GARAGE_ADMIN_TOKEN` in `sgrn.json` match `garage.toml`.
