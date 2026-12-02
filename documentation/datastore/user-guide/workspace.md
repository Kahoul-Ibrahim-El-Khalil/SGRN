---
title: Drive Workspace
description: Navigate Personal, Domain, User, and Service storage scopes in the SGRN Datastore Drive UI.
section: user-guide
audience:
  - user
  - admin
tags:
  - drive
  - workspace
  - scopes
order: 1
related_route: /drive
---

# Drive Workspace

The **Drive** page is the primary file explorer for SGRN Datastore. It provides a virtual filesystem view over content-addressed objects stored in Garage S3 and indexed in PostgreSQL.

## Storage Scopes

Use the scope tabs in the Drive toolbar to switch between namespaces within your organisation:

| Scope        | Visibility                          | Purpose                                                               |
| :----------- | :---------------------------------- | :-------------------------------------------------------------------- |
| **Personal** | All active users                    | Your private user workspace (`/personal`).                            |
| **Domains**  | All users (filtered by permissions) | Shared hierarchical operational namespaces (e.g. `production.line1`). |
| **Users**    | Admins only                         | Inspect and manage user workspaces within your organisation.          |
| **Services** | Admins only                         | Inspect and manage files produced by automated services.              |

> [!NOTE]
> The root (`/`) of **Domains**, **Users**, and **Services** is a virtual namespace listing—you cannot create folders or upload files directly at `/` until you open a specific domain, user, or service folder.

## Navigation & Views

- **Grid / List View**: Toggle between card grid and dense industrial table view in the toolbar.
- **Sorting & Search**: Sort by **Name**, **Size**, or **Modified** date, or filter the current listing using the toolbar search box.
- **Breadcrumb**: Click any segment in the breadcrumb bar to jump up the directory tree.
- **Multi-Selection & Bulk Actions**: Select multiple files or folders to move, copy, download as a `.zip` archive (`GET /api/v1/storage/drive/zip`), or delete in bulk (`POST /api/v1/storage/drive/bulk`).

## File Preview & Details

- Click a file to open the **File Preview Modal** (supports text, JSON, YAML, code with syntax highlighting, images, and PDFs).
- Open **Details** on any file to inspect its size, compression ratio, encryption status, SHA-512 content hash, and [Version History](versioning.md).
