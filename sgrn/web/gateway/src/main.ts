import { mount } from "svelte";
import App from "./App.svelte";
import "./styles/shared.css";
import "./styles/global.css";
import "./styles/polish.css";

const app = mount(App, {
  target: document.getElementById("app")!,
});

export default app;
