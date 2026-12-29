<script lang="ts">
  import { onMount } from "svelte";
  import {
    fetchAdminFile,
    fetchIdentityInfo,
    isAdminIdentity,
    isPlatformMounted,
    readAuthToken,
    rollbackAdminFile,
    saveAdminFile,
    triggerGatewayAction,
    type AdminResource,
  } from "../lib/adminClient";
  import { highlightCode } from "../lib/highlight";
  import AccessPanel from "../components/AccessPanel.svelte";

  type AdminTab = AdminResource | "access";
  let activeTab: AdminTab = "policy";
  let token = "";
  let platformMounted = false;
  let canAdmin = true;

  let path = "";
  let content = "";
  let loading = false;
  let busy = false;
  let status = "";
  let error = "";

  let highlightEl: HTMLPreElement | null = null;
  let gutterEl: HTMLDivElement | null = null;

  $: lang =
    activeTab === "config" ? "json" : activeTab === "schema" ? "scl" : "policy";
  $: highlightedHtml = highlightCode(content, lang);
  $: lineCount = Math.max(1, content.split("\n").length);

  function syncScroll(event: Event) {
    const target = event.currentTarget as HTMLTextAreaElement;
    if (highlightEl) {
      highlightEl.scrollTop = target.scrollTop;
      highlightEl.scrollLeft = target.scrollLeft;
    }
    if (gutterEl) {
      gutterEl.scrollTop = target.scrollTop;
    }
  }

  onMount(async () => {
    platformMounted = isPlatformMounted();
    token = readAuthToken();
    const info = await fetchIdentityInfo(token);
    canAdmin = isAdminIdentity(info);
    if (canAdmin && (token || !platformMounted)) {
      void load("policy");
    }
  });

  async function selectTab(tab: AdminTab) {
    activeTab = tab;
    error = "";
    status = "";
    if (tab !== "access" && canAdmin && (token || !platformMounted)) {
      await load(tab);
    }
  }

  async function load(resource: AdminResource) {
    loading = true;
    error = "";
    status = "";
    try {
      const result = await fetchAdminFile(resource, token);
      path = result.path;
      content = result.content;
    } catch (e: unknown) {
      error = e instanceof Error ? e.message : `Unable to load ${resource}`;
      path = "";
      content = "";
    } finally {
      loading = false;
    }
  }

  async function save() {
    if (activeTab === "access") return;
    busy = true;
    error = "";
    status = "";
    try {
      const result = await saveAdminFile(activeTab, content, token);
      if (activeTab === "policy" && result.reloaded) {
        status = "Policy saved and hot-reloaded (SIGHUP).";
      } else if (result.requires_restart) {
        status = `${activeTab} saved. Restart the gateway to apply changes.`;
      } else {
        status = `${activeTab} saved.`;
      }
    } catch (e: unknown) {
      error = e instanceof Error ? e.message : `Unable to save ${activeTab}`;
    } finally {
      busy = false;
    }
  }

  async function rollback() {
    if (activeTab === "access") return;
    if (!window.confirm(`Restore the previous ${activeTab} backup?`)) return;
    busy = true;
    error = "";
    status = "";
    try {
      const result = await rollbackAdminFile(activeTab, token);
      await load(activeTab);
      status =
        activeTab === "policy" && result.reloaded
          ? "Backup restored and policy hot-reloaded."
          : "Backup restored. Restart the gateway to apply changes.";
    } catch (e: unknown) {
      error =
        e instanceof Error ? e.message : `Unable to rollback ${activeTab}`;
    } finally {
      busy = false;
    }
  }

  async function gatewayAction(action: "reload" | "restart") {
    if (
      action === "restart" &&
      !window.confirm("Restart the gateway service now?")
    ) {
      return;
    }
    busy = true;
    error = "";
    status = "";
    try {
      await triggerGatewayAction(action, token);
      status =
        action === "reload"
          ? "Gateway policy reloaded (SIGHUP)."
          : "Gateway restart requested.";
    } catch (e: unknown) {
      error = e instanceof Error ? e.message : `Failed to ${action} gateway`;
    } finally {
      busy = false;
    }
  }
</script>

<div class="admin-page">
  <div class="admin-toolbar">
    <span class="toolbar-title">Gateway Administration</span>
    <div class="tabs" role="tablist">
      <button
        type="button"
        role="tab"
        aria-selected={activeTab === "policy"}
        class="tab-btn"
        class:active={activeTab === "policy"}
        on:click={() => void selectTab("policy")}
      >
        Policy (Hot-Reload)
      </button>
      <button
        type="button"
        role="tab"
        aria-selected={activeTab === "schema"}
        class="tab-btn"
        class:active={activeTab === "schema"}
        on:click={() => void selectTab("schema")}
      >
        Schema (.scl)
      </button>
      <button
        type="button"
        role="tab"
        aria-selected={activeTab === "config"}
        class="tab-btn"
        class:active={activeTab === "config"}
        on:click={() => void selectTab("config")}
      >
        Config (gateway.json)
      </button>
      <button
        type="button"
        role="tab"
        aria-selected={activeTab === "access"}
        class="tab-btn"
        class:active={activeTab === "access"}
        on:click={() => void selectTab("access")}
      >
        Accounts &amp; Paths
      </button>
    </div>
    <div class="spacer"></div>
    <button
      type="button"
      class="btn"
      disabled={busy || !platformMounted || !token}
      on:click={() => void gatewayAction("reload")}
    >
      Reload Policy
    </button>
    <button
      type="button"
      class="btn"
      disabled={busy || !platformMounted || !token}
      on:click={() => void gatewayAction("restart")}
    >
      Restart Gateway
    </button>
  </div>

  {#if activeTab === "access"}
    <AccessPanel {token} {canAdmin} />
  {:else if !canAdmin}
    <div class="notice">
      <strong>Administrator access required:</strong> Your account does not have platform
      administrator privileges to modify gateway policy, schema, or configuration.
    </div>
  {:else if platformMounted && !token}
    <div class="notice">
      <strong>Sign in required:</strong> Sign in through
      <a href="/sgrn/">SGRN Platform</a> as a platform administrator to edit gateway
      policy, schema, and configuration.
    </div>
  {:else}
    <div class="editor-shell">
      <div class="editor-meta">
        <span>{path || `gateway/${activeTab}`}</span>
        <div class="editor-actions">
          <button
            type="button"
            class="btn"
            disabled={loading || busy}
            on:click={() => void load(activeTab)}
          >
            Refresh
          </button>
          <button
            type="button"
            class="btn"
            disabled={loading || busy}
            on:click={() => void rollback()}
          >
            Rollback
          </button>
          <button
            type="button"
            class="btn btn-primary"
            disabled={loading || busy || !content}
            on:click={() => void save()}
          >
            {activeTab === "policy" ? "Save & Reload" : "Save"}
          </button>
        </div>
      </div>

      {#if status}
        <p class="banner ok" role="status">{status}</p>
      {/if}
      {#if error}
        <p class="banner err" role="alert">{error}</p>
      {/if}

      <div class="editor-container">
        <div class="editor-gutter" bind:this={gutterEl} aria-hidden="true">
          {#each Array(lineCount) as _, i}
            <span>{i + 1}</span>
          {/each}
        </div>
        <div class="editor-surface">
          <pre
            class="editor-highlight"
            bind:this={highlightEl}
            aria-hidden="true"><code>{@html highlightedHtml}{"\n"}</code></pre>
          <textarea
            class="editor-textarea"
            bind:value={content}
            on:scroll={syncScroll}
            disabled={loading || busy}
            spellcheck="false"
            placeholder={loading ? `Loading ${activeTab}…` : ""}></textarea>
        </div>
      </div>
    </div>
  {/if}
</div>

<style>
  .admin-page {
    display: flex;
    flex-direction: column;
    height: 100%;
    padding: 12px 16px;
    gap: 12px;
    overflow: hidden;
  }

  .admin-toolbar {
    display: flex;
    align-items: center;
    gap: 10px;
    flex-wrap: wrap;
  }

  .toolbar-title {
    font-size: 13px;
    font-weight: 700;
  }

  .tabs {
    display: flex;
    gap: 4px;
  }

  .tab-btn {
    padding: 5px 10px;
    font-size: 12px;
    border-radius: 5px;
    border: 1px solid var(--surface-border);
    background: var(--surface);
    color: var(--text-primary);
    cursor: pointer;
  }

  .tab-btn.active {
    background: var(--accent, #2563eb);
    color: #fff;
    border-color: var(--accent, #2563eb);
  }

  .spacer {
    flex: 1;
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

  .notice {
    padding: 14px 16px;
    border-radius: 6px;
    border: 1px solid var(--surface-border);
    background: var(--surface);
    font-size: 13px;
    line-height: 1.5;
  }

  .editor-shell {
    display: flex;
    flex-direction: column;
    flex: 1;
    min-height: 0;
    gap: 8px;
  }

  .editor-meta {
    display: flex;
    align-items: center;
    justify-content: space-between;
    gap: 10px;
    font-family: monospace;
    font-size: 12px;
    color: var(--text-muted);
  }

  .editor-actions {
    display: flex;
    gap: 6px;
  }

  .editor-container {
    display: flex;
    flex: 1;
    min-height: 280px;
    border-radius: 6px;
    border: 1px solid var(--surface-border);
    background: var(--surface);
    overflow: hidden;
  }

  .editor-gutter {
    display: flex;
    flex-direction: column;
    align-items: flex-end;
    padding: 12px 10px;
    min-width: 44px;
    font-family: "JetBrains Mono", "Consolas", monospace;
    font-size: 12.5px;
    line-height: 1.5;
    color: var(--text-muted);
    background: rgba(127, 127, 127, 0.06);
    border-right: 1px solid var(--surface-border);
    user-select: none;
    overflow: hidden;
  }

  .editor-surface {
    position: relative;
    flex: 1;
    min-width: 0;
    min-height: 0;
  }

  .editor-highlight,
  .editor-textarea {
    position: absolute;
    inset: 0;
    margin: 0;
    width: 100%;
    height: 100%;
    padding: 12px;
    font-family: "JetBrains Mono", "Consolas", monospace;
    font-size: 12.5px;
    line-height: 1.5;
    tab-size: 2;
    white-space: pre;
    overflow: auto;
    border: 0;
    box-sizing: border-box;
  }

  .editor-highlight {
    pointer-events: none;
    color: var(--text-primary);
    background: transparent;
  }

  .editor-highlight :global(.tok-kw) {
    color: #c678dd;
    font-weight: 600;
  }

  .editor-highlight :global(.tok-type) {
    color: #56b6c2;
  }

  .editor-highlight :global(.tok-key) {
    color: #61afef;
  }

  .editor-highlight :global(.tok-str) {
    color: #98c379;
  }

  .editor-highlight :global(.tok-num) {
    color: #d19a66;
  }

  .editor-highlight :global(.tok-com) {
    color: #7f848e;
    font-style: italic;
  }

  .editor-highlight :global(.tok-fn) {
    color: #e5c07b;
  }

  .editor-textarea {
    background: transparent;
    color: transparent;
    caret-color: var(--text-primary);
    resize: none;
    outline: none;
  }

  .editor-textarea::selection {
    background: rgba(97, 175, 239, 0.28);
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
