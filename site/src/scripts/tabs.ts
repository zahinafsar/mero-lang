for (const group of document.querySelectorAll("[data-tabs]")) {
  const tabs = [...group.querySelectorAll<HTMLButtonElement>("[role=tab]")];
  const panels = [...group.querySelectorAll<HTMLElement>("[role=tabpanel]")];

  const select = (selected: number) => {
    tabs.forEach((tab, index) => {
      tab.setAttribute("aria-selected", String(index === selected));
      tab.tabIndex = -1;
      panels[index].hidden = index !== selected;
    });
    tabs[selected].tabIndex = 0;
  };

  tabs.forEach((tab, index) => {
    tab.addEventListener("click", () => select(index));
    tab.addEventListener("keydown", (event) => {
      let target = index;
      if (event.key === "ArrowRight" || event.key === "ArrowDown") {
        target = (index + 1) % tabs.length;
      } else if (event.key === "ArrowLeft" || event.key === "ArrowUp") {
        target = (index + tabs.length - 1) % tabs.length;
      } else if (event.key === "Home") {
        target = 0;
      } else if (event.key === "End") {
        target = tabs.length - 1;
      } else {
        return;
      }
      event.preventDefault();
      select(target);
      tabs[target].focus();
    });
  });
}
