interface Page {
  title: string;
  description: string;
  section: string;
  href: string;
  text: string;
}

const find = <T extends Element>(selector: string) => {
  const element = document.querySelector<T>(selector);
  if (element === null) {
    throw new Error(`The page has no ${selector} element`);
  }
  return element;
};

const dialog = find<HTMLDialogElement>("[data-search]");
const input = find<HTMLInputElement>("[data-search-input]");
const results = find<HTMLUListElement>("[data-search-results]");
const message = find<HTMLElement>("[data-search-message]");
let pages: Page[] = [];

const showMessage = (text: string) => {
  message.textContent = text;
  message.hidden = text === "";
};

const score = (page: Page, words: string[]) => {
  const title = page.title.toLowerCase();
  const text = `${page.section} ${page.description} ${page.text}`.toLowerCase();
  let total = 0;
  for (const word of words) {
    if (title.includes(word)) {
      total += 10;
    } else if (text.includes(word)) {
      total += 1;
    } else {
      return 0;
    }
  }
  return total;
};

const createResult = (page: Page) => {
  const item = document.createElement("li");
  const anchor = document.createElement("a");
  const title = document.createElement("strong");
  const description = document.createElement("span");
  anchor.href = page.href;
  title.textContent = page.title;
  description.textContent = page.description;
  anchor.append(title, description);
  item.append(anchor);
  return item;
};

const update = () => {
  const words = input.value.toLowerCase().split(/\s+/).filter((word) => word !== "");
  if (pages.length === 0) {
    return;
  }
  const matches = pages
    .map((page) => ({ page, score: score(page, words) }))
    .filter((match) => words.length === 0 || match.score > 0)
    .sort((left, right) => right.score - left.score);
  results.replaceChildren(...matches.map((match) => createResult(match.page)));
  if (matches.length === 0) {
    showMessage("No pages match");
  } else {
    showMessage("");
  }
};

const load = async () => {
  const address = dialog.dataset.index;
  if (address === undefined) {
    throw new Error("The search dialog has no index address");
  }
  const response = await fetch(address);
  if (!response.ok) {
    throw new Error(`The search index returned ${response.status}`);
  }
  pages = await response.json();
};

const open = async () => {
  if (!dialog.open) {
    dialog.showModal();
  }
  input.select();
  if (pages.length === 0) {
    showMessage("Loading");
    try {
      await load();
    } catch (error) {
      console.error(error);
      showMessage("Search could not be loaded");
      return;
    }
  }
  update();
};

for (const button of document.querySelectorAll("[data-search-open]")) {
  button.addEventListener("click", open);
}
find("[data-search-close]").addEventListener("click", () => dialog.close());
dialog.addEventListener("click", (event) => {
  if (event.target === dialog) {
    dialog.close();
  }
});
input.addEventListener("input", update);
dialog.addEventListener("keydown", (event) => {
  if (event.key !== "ArrowDown" && event.key !== "ArrowUp") {
    return;
  }
  event.preventDefault();
  const stops: HTMLElement[] = [input, ...results.querySelectorAll("a")];
  const position = stops.findIndex((stop) => stop === document.activeElement);
  let target = position + 1;
  if (event.key === "ArrowUp") {
    target = position - 1;
  }
  stops[(target + stops.length) % stops.length].focus();
});
document.addEventListener("keydown", (event) => {
  if ((event.metaKey || event.ctrlKey) && event.key.toLowerCase() === "k") {
    event.preventDefault();
    open();
  }
});
