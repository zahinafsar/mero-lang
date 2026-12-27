const base = import.meta.env.BASE_URL.replace(/\/$/, "");

export const link = (path: string) => base + path;

export const repository = "https://github.com/zahinafsar/trust-lang";

export const absolute = (path: string, site: URL | undefined) => {
  if (site === undefined) {
    throw new Error("astro.config.mjs must set `site`");
  }
  return new URL(link(path), site).href;
};
