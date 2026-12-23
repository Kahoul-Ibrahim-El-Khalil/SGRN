# `sgrn` lifecycle controller

Normal installation:

```text
sgrn install
```

Local development installation:

```text
sgrn dev install
```

`sgrn dev install` uses the same deployment pipeline and data directory, but
explicitly enables the development SQL fixtures. It creates the deterministic
`dev-service` credentials from `postgres/seed_dev_service.sql` and the SDK test
service. A normal `sgrn install` does not create either service. The dev
profile is intended for a disposable local database; do not use its fixed
credentials on a shared or production deployment.

An existing data directory is preserved by the installer. To create a fresh
development database, use a new `--data-dir` or deliberately rebuild through
the datastore bootstrap command after taking the required backup.
