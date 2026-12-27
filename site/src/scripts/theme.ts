const root = document.documentElement;

for (const button of document.querySelectorAll("[data-theme-toggle]")) {
  button.addEventListener("click", () => {
    let theme = "dark";
    if (root.dataset.theme === "dark") {
      theme = "light";
    }
    root.dataset.theme = theme;
    localStorage.setItem("theme", theme);
  });
}
