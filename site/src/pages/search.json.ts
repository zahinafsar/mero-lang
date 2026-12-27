import type { APIRoute } from "astro";
import { getSections } from "../lib/docs";

export const GET: APIRoute = async () => {
  const sections = await getSections();
  const pages = sections.flatMap((section) => section.pages).map((page) => {
    const { body } = page.entry;
    if (body === undefined) {
      throw new Error(`The docs page "${page.entry.id}" has no text`);
    }
    return {
      title: page.entry.data.title,
      description: page.entry.data.description,
      section: page.section,
      href: page.href,
      text: body.replace(/[`*#|]/g, "").replace(/\]\([^)]*\)/g, "").replace(/\s+/g, " "),
    };
  });
  return new Response(JSON.stringify(pages), { headers: { "Content-Type": "application/json" } });
};
