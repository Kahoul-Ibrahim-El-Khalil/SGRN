---
title: AngelScript Automation
description: Script datastore_shell workflows using the embedded AngelScript REPL and global bindings.
section: sdk
audience:
  - developer
  - operator
tags:
  - angelscript
  - automation
  - cli
order: 3
---

# AngelScript Automation

`datastore_shell` embeds an AngelScript engine (`angelscript-bindings.cpp`) so repetitive storage, backup, and administrative tasks can be automated.

## Registered Global Functions

- **Session & Connection**: `connectService(url, token, secret)`, `loginUser(url, email, password)`, `logout()`, `isConnected()`, `whoami()`, `sessionInfo()`, `changePassword(old, new)`
- **Storage & Navigation**: `getScope()`, `currentPath()`, `cat(remotePath)`, `rput(localPath, remotePath, chunkSize, encrypt = false)`, `storageStats()`, `storageInfo()`
- **Administration**: `listUsers()`, `createService(name, kind)`, `listServices()`, `listOrgs()`, `listDomains()`, `sessions()`, `webhooks()`, `webhookDel(id)`

## Example: Automated Encrypted Backup & Webhook Check

```cpp
// Connect as a human admin or automated service
loginUser("http://localhost:5001", "admin@example.com", "secret");

if (isConnected()) {
    // Resumable encrypted upload (5 MiB chunks, encrypt = true)
    string uploadId = rput(
        "/var/backups/nightly.tar.zst",
        "/backups/nightly.tar.zst",
        5242880,
        true
    );
    Print("Completed upload: " + uploadId);
    Print(storageStats());
}

logout();
```
