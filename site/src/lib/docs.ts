import { getCollection, type CollectionEntry } from "astro:content";
import { link } from "./site";

const outline = [
  { title: "Get started", pages: ["introduction", "installation", "first-program", "editor-setup"] },
  { title: "Language", pages: ["variables", "number-types", "operators", "control-flow", "functions", "strings", "arrays", "objects", "classes", "unions", "tuples-and-casts", "generics", "type-operators", "collections", "iterators", "error-handling", "modules", "memory", "async", "threads", "c-libraries"] },
  { title: "Library", pages: ["files", "processes", "json", "regular-expressions", "math-and-time", "urls", "networking", "http", "cryptography"] },
  { title: "Tools", pages: ["command-line", "testing", "debugging", "profiling", "platforms", "build-modes", "errors"] },
  { title: "Reference", pages: ["reference"] },
  { title: "Project", pages: ["status", "benchmarks", "contributing"] },
];

export interface DocsPage {
  entry: CollectionEntry<"docs">;
  section: string;
  href: string;
}

export interface DocsSection {
  title: string;
  pages: DocsPage[];
}

export const docsHref = (id: string) => {
  if (id === "introduction") {
    return link("/docs/");
  }
  return link(`/docs/${id}/`);
};

export async function getSections(): Promise<DocsSection[]> {
  const entries = new Map((await getCollection("docs")).map((entry) => [entry.id, entry]));
  const sections = outline.map((section) => {
    const pages = section.pages.map((id) => {
      const entry = entries.get(id);
      if (entry === undefined) {
        throw new Error(`The docs outline lists "${id}" but src/content/docs/${id}.md does not exist`);
      }
      entries.delete(id);
      return { entry, section: section.title, href: docsHref(id) };
    });
    return { title: section.title, pages };
  });
  if (entries.size > 0) {
    throw new Error(`These docs pages are missing from the outline: ${[...entries.keys()].join(", ")}`);
  }
  return sections;
}
