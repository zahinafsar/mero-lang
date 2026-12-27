import { defineConfig } from "astro/config";

export default defineConfig({
  site: "https://zahinafsar.github.io",
  base: "/trust-lang",
  trailingSlash: "always",
  markdown: {
    shikiConfig: {
      themes: { light: "github-light", dark: "github-dark" },
      defaultColor: false,
    },
  },
});
