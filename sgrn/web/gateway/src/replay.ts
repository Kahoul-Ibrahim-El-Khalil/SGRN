import { mount } from "svelte";
import ReplayApp from "./ReplayApp.svelte";
import "./styles/shared.css";
import "./styles/global.css";

const app = mount(ReplayApp, {
  target: document.getElementById("app")!,
});

export default app;
