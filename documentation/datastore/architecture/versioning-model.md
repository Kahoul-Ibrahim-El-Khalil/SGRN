---
title: Versioning Model
description: Anchor-delta version storage, checkpoints, and background compaction.
section: architecture
audience:
  - developer
tags:
  - architecture
  - versioning
  - delta
order: 3
---

# Versioning Model

Every update to an existing file path appends an immutable row to `storage.file_versions` (`009_file_versioning.sql`).

- **Anchor (`FULL` / `CHECKPOINT`)**: Stores a complete content-addressed object reference.
- **Delta (`DELTA`)**: Stores a compact binary delta relative to a prior anchor, reducing storage for incremental changes.
- **Reconstruction**: On version download (`GET /api/v1/storage/files/versions?version=N`), the server replays the delta chain over its nearest anchor.
- **Background Compactor**: `startVersionCompactor` periodically promotes long delta chains into fresh checkpoints to bound reconstruction latency.
