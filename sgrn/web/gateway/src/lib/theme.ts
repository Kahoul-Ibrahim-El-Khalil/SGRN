import { writable } from "svelte/store";

const initial_theme =
  typeof localStorage !== "undefined"
    ? localStorage.getItem("sgrn-theme") || "light"
    : "light";
export const theme = writable(initial_theme);

theme.subscribe((t_value) => {
  if (typeof localStorage !== "undefined") {
    localStorage.setItem("sgrn-theme", t_value);
  }
  if (typeof document !== "undefined") {
    document.documentElement.setAttribute("data-theme", t_value);
  }
});
