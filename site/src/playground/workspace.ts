import type { createEditor, Model } from "./editor";
import type { Files } from "./examples";

type Editor = ReturnType<typeof createEditor>;

interface Folder {
  folders: Map<string, Folder>;
  files: string[];
}

const icon = (name: string) => {
  const template = document.querySelector<HTMLTemplateElement>(`template[data-icon="${name}"]`);
  if (template === null) {
    throw new Error(`the page has no ${name} icon`);
  }
  return template.content.cloneNode(true);
};

const createButton = (className: string, label: string, onClick: () => void) => {
  const button = document.createElement("button");
  button.type = "button";
  button.className = className;
  button.setAttribute("aria-label", label);
  button.addEventListener("click", onClick);
  return button;
};

const baseName = (path: string) => path.slice(path.lastIndexOf("/") + 1);

const buildTree = (paths: Iterable<string>) => {
  const root: Folder = { folders: new Map(), files: [] };
  for (const path of [...paths].sort()) {
    let folder = root;
    for (const part of path.split("/").slice(0, -1)) {
      const child = folder.folders.get(part) ?? { folders: new Map(), files: [] };
      folder.folders.set(part, child);
      folder = child;
    }
    folder.files.push(path);
  }
  return root;
};

export const createWorkspace = (editor: Editor, tree: HTMLElement, tabList: HTMLElement, onChange: () => void) => {
  const models = new Map<string, Model>();
  const closedFolders = new Set<string>();
  let tabs: string[] = [];
  let current = "";

  const closeFolders = () => {
    for (const name of models.keys()) {
      for (let end = name.indexOf("/"); end !== -1; end = name.indexOf("/", end + 1)) {
        closedFolders.add(name.slice(0, end + 1));
      }
    }
  };

  const openFoldersOf = (name: string) => {
    for (const folder of closedFolders) {
      if (name.startsWith(folder)) {
        closedFolders.delete(folder);
      }
    }
  };

  const show = (name: string) => {
    current = name;
    openFoldersOf(name);
    if (!tabs.includes(name)) {
      tabs.push(name);
    }
    editor.show(models.get(name) as Model);
    render();
  };

  const open = (name: string) => {
    if (name !== current) {
      show(name);
    }
  };

  const openAndFocus = (name: string) => {
    open(name);
    editor.focus();
  };

  const closeTab = (name: string) => {
    const position = tabs.indexOf(name);
    tabs = tabs.filter((tab) => tab !== name);
    if (name === current) {
      show(tabs[Math.min(position, tabs.length - 1)] ?? [...models.keys()][0]);
    } else {
      render();
    }
  };

  const remove = (name: string) => {
    const position = tabs.indexOf(name);
    models.delete(name);
    tabs = tabs.filter((tab) => tab !== name);
    if (name === current) {
      show(tabs[Math.min(position, tabs.length - 1)] ?? [...models.keys()][0]);
    }
    onChange();
    render();
  };

  const createRow = (label: string, depth: number, ...icons: Node[]) => {
    const row = createButton("ide-row", label, () => {});
    const text = document.createElement("span");
    text.textContent = label;
    row.style.setProperty("--depth", String(depth));
    row.append(...icons, text);
    return row;
  };

  const renderFolder = (folder: Folder, path: string, depth: number): HTMLElement[] => {
    const items: HTMLElement[] = [];
    for (const [name, child] of folder.folders) {
      const childPath = `${path}${name}/`;
      const isOpen = !closedFolders.has(childPath);
      const item = document.createElement("li");
      let folderIcon = "folder";
      if (isOpen) {
        folderIcon = "folder-open";
      }
      const row = createRow(name, depth, icon(folderIcon));
      row.setAttribute("aria-expanded", String(isOpen));
      row.addEventListener("click", () => {
        if (isOpen) {
          closedFolders.add(childPath);
        } else {
          closedFolders.delete(childPath);
        }
        render();
      });
      item.append(row);
      if (isOpen) {
        const list = document.createElement("ul");
        list.append(...renderFolder(child, childPath, depth + 1));
        item.append(list);
      }
      items.push(item);
    }
    for (const file of folder.files) {
      const item = document.createElement("li");
      const row = createRow(baseName(file), depth, icon("file"));
      row.addEventListener("click", () => openAndFocus(file));
      if (file === current) {
        row.setAttribute("aria-current", "true");
      }
      item.append(row);
      if (models.size > 1) {
        const button = createButton("ide-icon ide-delete", `Delete ${file}`, () => remove(file));
        button.append(icon("delete"));
        item.append(button);
      }
      items.push(item);
    }
    return items;
  };

  const renderTab = (name: string) => {
    const tab = document.createElement("div");
    tab.className = "ide-tab";
    const label = createButton("ide-tab-label", name, () => openAndFocus(name));
    label.title = name;
    label.append(icon("file"), baseName(name));
    if (name === current) {
      tab.dataset.current = "";
      label.setAttribute("aria-current", "true");
    }
    tab.append(label);
    if (tabs.length > 1) {
      const button = createButton("ide-icon", `Close ${name}`, () => closeTab(name));
      button.append(icon("close"));
      tab.append(button);
    }
    return tab;
  };

  function render() {
    tree.replaceChildren(...renderFolder(buildTree(models.keys()), "", 0));
    tabList.replaceChildren(...tabs.map(renderTab));
    tabList.querySelector("[data-current]")?.scrollIntoView({ block: "nearest", inline: "nearest" });
  }

  const load = (files: Files, first: string) => {
    models.clear();
    closedFolders.clear();
    for (const [name, content] of Object.entries(files)) {
      models.set(name, editor.createModel(content));
    }
    closeFolders();
    tabs = [];
    show(first);
  };

  const add = (name: string) => {
    models.set(name, editor.createModel(""));
    onChange();
    openAndFocus(name);
  };

  const read = (): Files => {
    return Object.fromEntries([...models].map(([name, model]) => [name, model.state.doc.toString()]));
  };

  return { add, current: () => current, has: (name: string) => models.has(name), load, open, read };
};
