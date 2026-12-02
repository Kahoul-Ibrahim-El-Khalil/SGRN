---
title: Datastore Shell CLI
description: Interactive and scripted CLI (datastore_shell) for storage navigation, resumable transfers, versioning, and administration.
section: sdk
audience:
  - operator
  - developer
  - admin
tags:
  - cli
  - shell
  - rput
order: 2
---

# Datastore Shell CLI (`datastore_shell`)

`datastore_shell` is an interactive REPL and scriptable CLI client built on `sgrn_datastore_client`.

## Connection & Authentication

```bash
# Interactive launch
datastore_shell

# Connect inside the shell as a user or automated service
connect http://localhost:5001
login alice@example.com
# Or for an automated service:
connect-service http://localhost:5001 <token> <secret>
```

## Path & Authority Conventions

- Navigate scopes with `scope personal|domains|users|automated_services`.
- Canonical authority paths are supported directly:
  - Domain files: `/file/<path>/<name>@<organisation>-<domain>[.<subdomain>...]`
  - User files: `/file/<path>/<name>@<organisation>-<user>@<mail-domain>`
- Domain labels must be lower-case.

## Command Reference

| Command                                  | Arguments                                       | Description                                                   |
| :--------------------------------------- | :---------------------------------------------- | :------------------------------------------------------------ |
| `ls`, `cd`, `pwd`                        | `[PATH]`                                        | Navigate virtual Drive directories                            |
| `mkdir`, `rm`, `mv`, `cp`                | `<PATH>`                                        | Create folders, delete, move/rename, or copy items            |
| `get`, `put`, `cat`                      | `<FILE>`                                        | Download, upload, or print text file contents                 |
| `rput`                                   | `<LOCAL> [REMOTE] [--chunk-size B] [--encrypt]` | Resumable chunked upload with optional AES-256-GCM encryption |
| `upload-status`, `upload-abort`          | `<UPLOAD-ID>`                                   | Inspect or cancel a resumable upload session                  |
| `versions`, `vget`, `vrestore`, `vtrim`  | `<PATH> ...`                                    | List, download, restore, or prune file versions               |
| `sessions`                               | —                                               | List active sessions (admin)                                  |
| `webhooks`, `webhook-add`, `webhook-del` | `...`                                           | Manage event webhooks (admin)                                 |
| `whoami`, `logout`                       | —                                               | Show current session identity or sign out                     |
