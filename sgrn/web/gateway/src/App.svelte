<script lang="ts">
  import { onMount } from "svelte";
  import Router from "svelte-spa-router";
  import Dashboard from "./pages/Dashboard.svelte";
  import Projections from "./pages/Projections.svelte";
  import SecurityPolicy from "./pages/SecurityPolicy.svelte";
  import Admin from "./pages/Admin.svelte";
  import DocsLayout from "./pages/DocsLayout.svelte";
  import Header from "./components/Header.svelte";
  import { theme } from "./lib/theme";
  import { bootTelemetry } from "./lib/bootTelemetry";
  theme.subscribe(() => {});

  const routes = {
    "/": Dashboard,
    "/projections": Projections,
    "/policy": SecurityPolicy,
    "/admin": Admin,
    "/docs": DocsLayout,
    "/docs/:doc": DocsLayout,
  };

  onMount(() => {
    bootTelemetry();
  });
</script>

<div class="app-container">
  <Header />
  <div class="main-body">
    <Router {routes} />
  </div>
</div>
