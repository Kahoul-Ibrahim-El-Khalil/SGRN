<script lang="ts">
  import { onMount } from "svelte";
  import {
    bootstrapGatewayAdmin,
    createGatewayPathRule,
    createGatewayUser,
    deleteGatewayPathRule,
    deleteGatewayUser,
    fetchGatewayAuthMe,
    listGatewayPathRules,
    listGatewayUsers,
    loginGatewayLocal,
    logoutGatewayLocal,
    readGatewayLocalToken,
    saveGatewayLocalToken,
    type GatewayAuthStatus,
    type GatewayPathRule,
    type GatewayUser,
  } from "../lib/adminClient";

  export let token = "";
  export let canAdmin = true;

  let localToken = "";
  let gwAuth: GatewayAuthStatus | null = null;
  let gwUsers: GatewayUser[] = [];
  let gwRules: GatewayPathRule[] = [];
  let busy = false;
  let status = "";
  let error = "";

  let loginUser = "";
  let loginPass = "";
  let newUsername = "";
  let newPassword = "";
  let newRole: "admin" | "operator" | "viewer" = "viewer";
  let newPrefix = "/data/DB1";
  let newVisibility: "public" | "private" = "private";
  let newRuleUserId = 0;
  let newAccess: "read" | "write" = "read";

  $: effectiveToken = localToken || token;

  onMount(() => {
    localToken = readGatewayLocalToken();
    void refreshAccess();
  });

  async function refreshAccess() {
    try {
      gwAuth = await fetchGatewayAuthMe(localToken);
      if (
        gwAuth.db_available &&
        (gwAuth.authenticated || canAdmin || !gwAuth.initialized)
      ) {
        const [u, r] = await Promise.all([
          listGatewayUsers(effectiveToken),
          listGatewayPathRules(effectiveToken),
        ]);
        gwUsers = u;
        gwRules = r;
      }
    } catch (e: unknown) {
      error =
        e instanceof Error ? e.message : "Unable to load gateway accounts";
    }
  }

  async function run(action: () => Promise<string | void>) {
    busy = true;
    error = "";
    try {
      const msg = await action();
      if (msg) status = msg;
      await refreshAccess();
    } catch (e: unknown) {
      error = e instanceof Error ? e.message : "Request failed";
    } finally {
      busy = false;
    }
  }

  const handleBootstrap = () =>
    run(async () => {
      const res = await bootstrapGatewayAdmin(loginUser.trim(), loginPass);
      localToken = res.token;
      saveGatewayLocalToken(localToken);
      loginPass = "";
      return `Initialized gateway admin '${res.user.username}'.`;
    });

  const handleLocalLogin = () =>
    run(async () => {
      const res = await loginGatewayLocal(loginUser.trim(), loginPass);
      localToken = res.token;
      saveGatewayLocalToken(localToken);
      loginPass = "";
      return `Signed in as '${res.user.username}' (${res.user.role}).`;
    });

  async function handleLocalLogout() {
    await logoutGatewayLocal(localToken).catch(() => undefined);
    localToken = "";
    saveGatewayLocalToken("");
    await refreshAccess();
  }

  const handleAddUser = () =>
    run(async () => {
      await createGatewayUser(
        {
          username: newUsername.trim(),
          password: newPassword,
          role: newRole,
          source: "local",
        },
        effectiveToken,
      );
      newUsername = "";
      newPassword = "";
      return "User created.";
    });

  const handleDeleteUser = (id: number) => {
    if (!window.confirm("Delete this gateway account and its path rules?"))
      return;
    void run(() => deleteGatewayUser(id, effectiveToken).then(() => undefined));
  };

  const handleAddRule = () =>
    run(async () => {
      await createGatewayPathRule(
        {
          path_prefix: newPrefix.trim(),
          visibility: newVisibility,
          user_id: newVisibility === "public" ? 0 : Number(newRuleUserId) || 0,
          access: newAccess,
        },
        effectiveToken,
      );
      return "Path rule added.";
    });

  const handleDeleteRule = (id: number) =>
    void run(() =>
      deleteGatewayPathRule(id, effectiveToken).then(() => undefined),
    );
</script>

<div class="access-shell">
  {#if status}
    <p class="banner ok" role="status">{status}</p>
  {/if}
  {#if error}
    <p class="banner err" role="alert">{error}</p>
  {/if}

  {#if gwAuth && !gwAuth.db_available}
    <div class="notice">
      <strong>Gateway SQLite database unavailable:</strong> Start the gateway with
      persistence enabled so it can store independent accounts and path visibility
      rules.
    </div>
  {:else if gwAuth && !gwAuth.initialized}
    <div class="access-card">
      <h3>Initialize Gateway Admin Account</h3>
      <p class="muted">
        Create the first local admin account stored in the gateway's own SQLite
        database (independent from Datastore).
      </p>
      <div class="form-row">
        <input
          class="field"
          placeholder="Admin username"
          bind:value={loginUser}
        />
        <input
          class="field"
          type="password"
          placeholder="Password (min 6 chars)"
          bind:value={loginPass}
        />
        <button
          type="button"
          class="btn btn-primary"
          disabled={busy || !loginUser.trim() || loginPass.length < 6}
          on:click={() => void handleBootstrap()}
        >
          Create Admin
        </button>
      </div>
    </div>
  {:else if gwAuth && !gwAuth.authenticated && !canAdmin}
    <div class="access-card">
      <h3>Gateway Admin Sign In</h3>
      <div class="form-row">
        <input class="field" placeholder="Username" bind:value={loginUser} />
        <input
          class="field"
          type="password"
          placeholder="Password"
          bind:value={loginPass}
        />
        <button
          type="button"
          class="btn btn-primary"
          disabled={busy || !loginUser.trim() || !loginPass}
          on:click={() => void handleLocalLogin()}
        >
          Sign In
        </button>
      </div>
    </div>
  {:else}
    {#if gwAuth?.authenticated && gwAuth.user}
      <div class="meta-bar">
        <span
          >Local session: <strong>{gwAuth.user.username}</strong> ({gwAuth.user
            .role})</span
        >
        <button
          type="button"
          class="btn"
          on:click={() => void handleLocalLogout()}>Sign Out</button
        >
      </div>
    {/if}

    <div class="access-grid">
      <section class="access-card">
        <h3>Gateway Accounts</h3>
        <div class="form-row">
          <input
            class="field"
            placeholder="Username"
            bind:value={newUsername}
          />
          <input
            class="field"
            type="password"
            placeholder="Password (min 6)"
            bind:value={newPassword}
          />
          <select class="field" bind:value={newRole}>
            <option value="viewer">viewer</option>
            <option value="operator">operator</option>
            <option value="admin">admin</option>
          </select>
          <button
            type="button"
            class="btn btn-primary"
            disabled={busy || !newUsername.trim() || newPassword.length < 6}
            on:click={() => void handleAddUser()}
          >
            Add
          </button>
        </div>
        <table class="access-table">
          <thead
            ><tr
              ><th>ID</th><th>User</th><th>Role</th><th>Source</th><th></th></tr
            ></thead
          >
          <tbody>
            {#each gwUsers as u (u.id)}
              <tr>
                <td>{u.id}</td>
                <td>{u.username}</td>
                <td>{u.role}</td>
                <td>{u.source}</td>
                <td>
                  <button
                    type="button"
                    class="btn"
                    disabled={busy}
                    on:click={() => handleDeleteUser(u.id)}
                  >
                    Delete
                  </button>
                </td>
              </tr>
            {:else}
              <tr><td colspan="5" class="muted">No local accounts yet.</td></tr>
            {/each}
          </tbody>
        </table>
      </section>

      <section class="access-card">
        <h3>Path Visibility Rules</h3>
        <div class="form-row">
          <input class="field" placeholder="/data/DB1" bind:value={newPrefix} />
          <select class="field" bind:value={newVisibility}>
            <option value="private">private</option>
            <option value="public">public</option>
          </select>
          <select
            class="field"
            bind:value={newRuleUserId}
            disabled={newVisibility === "public"}
          >
            <option value={0}>Any signed-in</option>
            {#each gwUsers as u (u.id)}
              <option value={u.id}>{u.username}</option>
            {/each}
          </select>
          <select class="field" bind:value={newAccess}>
            <option value="read">read</option>
            <option value="write">write</option>
          </select>
          <button
            type="button"
            class="btn btn-primary"
            disabled={busy || !newPrefix.trim()}
            on:click={() => void handleAddRule()}
          >
            Add
          </button>
        </div>
        <table class="access-table">
          <thead
            ><tr
              ><th>Prefix</th><th>Visibility</th><th>User</th><th>Access</th><th
              ></th></tr
            ></thead
          >
          <tbody>
            {#each gwRules as r (r.id)}
              <tr>
                <td><code>{r.path_prefix}</code></td>
                <td>{r.visibility}</td>
                <td>
                  {r.visibility === "public"
                    ? "everyone"
                    : r.user_id === 0
                      ? "any user"
                      : (gwUsers.find((u) => u.id === r.user_id)?.username ??
                        `#${r.user_id}`)}
                </td>
                <td>{r.access}</td>
                <td>
                  <button
                    type="button"
                    class="btn"
                    disabled={busy}
                    on:click={() => handleDeleteRule(r.id)}
                  >
                    Delete
                  </button>
                </td>
              </tr>
            {:else}
              <tr><td colspan="5" class="muted">No path rules yet.</td></tr>
            {/each}
          </tbody>
        </table>
      </section>
    </div>
  {/if}
</div>

<style>
  .access-shell {
    display: flex;
    flex-direction: column;
    gap: 12px;
    overflow: auto;
    flex: 1;
  }

  .meta-bar {
    display: flex;
    align-items: center;
    justify-content: space-between;
    font-family: monospace;
    font-size: 12px;
    color: var(--text-muted);
  }

  .access-grid {
    display: grid;
    grid-template-columns: repeat(auto-fit, minmax(360px, 1fr));
    gap: 12px;
  }

  .access-card {
    display: flex;
    flex-direction: column;
    gap: 10px;
    padding: 14px;
    border-radius: 6px;
    border: 1px solid var(--surface-border);
    background: var(--surface);
  }

  .access-card h3 {
    margin: 0;
    font-size: 13px;
  }

  .muted {
    margin: 0;
    font-size: 12px;
    color: var(--text-muted);
  }

  .notice {
    padding: 14px 16px;
    border-radius: 6px;
    border: 1px solid var(--surface-border);
    background: var(--surface);
    font-size: 13px;
    line-height: 1.5;
  }

  .form-row {
    display: flex;
    flex-wrap: wrap;
    gap: 6px;
  }

  .field {
    padding: 5px 8px;
    font-size: 12px;
    border-radius: 5px;
    border: 1px solid var(--surface-border);
    background: transparent;
    color: var(--text-primary);
    min-width: 110px;
  }

  .btn {
    padding: 5px 10px;
    font-size: 12px;
    border-radius: 5px;
    border: 1px solid var(--surface-border);
    background: var(--surface);
    color: var(--text-primary);
    cursor: pointer;
  }

  .btn:disabled {
    opacity: 0.5;
    cursor: not-allowed;
  }

  .btn-primary {
    background: var(--accent, #2563eb);
    color: #fff;
    border-color: var(--accent, #2563eb);
  }

  .access-table {
    width: 100%;
    border-collapse: collapse;
    font-size: 12px;
  }

  .access-table th,
  .access-table td {
    text-align: left;
    padding: 6px 8px;
    border-bottom: 1px solid var(--surface-border);
  }

  .access-table th {
    color: var(--text-muted);
    font-weight: 600;
  }

  .banner {
    margin: 0;
    padding: 8px 12px;
    border-radius: 6px;
    font-size: 12.5px;
  }

  .banner.ok {
    border: 1px solid rgba(34, 197, 94, 0.4);
    background: rgba(34, 197, 94, 0.1);
  }

  .banner.err {
    border: 1px solid rgba(239, 68, 68, 0.4);
    background: rgba(239, 68, 68, 0.1);
  }
</style>
