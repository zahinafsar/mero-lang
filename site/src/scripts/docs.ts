const labels = new Map([
  ["sh", "bash"],
  ["ts", "trust"],
  ["text", "output"],
  ["json", "json"],
]);
const template = document.querySelector<HTMLTemplateElement>("[data-copy-template]");

for (const block of document.querySelectorAll<HTMLElement>("[data-prose] pre")) {
  const button = template?.content.querySelector("button")?.cloneNode(true);
  if (!(button instanceof HTMLButtonElement)) {
    throw new Error("The docs layout has no copy button template");
  }
  button.dataset.copy = block.innerText.trimEnd();
  const frame = document.createElement("div");
  frame.className = "code-frame";
  const bar = document.createElement("div");
  bar.className = "code-bar";
  const title = document.createElement("span");
  const language = block.dataset.language;
  const label = language && labels.get(language);
  if (label) {
    title.textContent = label;
  }
  bar.append(title, button);
  block.replaceWith(frame);
  frame.append(bar, block);
}

const links = [...document.querySelectorAll<HTMLAnchorElement>("[data-outline] a")];
const headings = links.flatMap((link) => {
  const heading = document.getElementById(decodeURIComponent(link.hash.slice(1)));
  if (heading === null) {
    return [];
  }
  return [{ link, heading }];
});

const markCurrent = () => {
  let current = headings[0];
  for (const candidate of headings) {
    if (candidate.heading.getBoundingClientRect().top < 140) {
      current = candidate;
    }
  }
  for (const { link } of headings) {
    if (link === current.link) {
      link.setAttribute("aria-current", "true");
    } else {
      link.removeAttribute("aria-current");
    }
  }
};

if (headings.length > 0) {
  markCurrent();
  document.addEventListener("scroll", markCurrent, { passive: true });
}
