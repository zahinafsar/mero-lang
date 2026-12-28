export const createDropdown = (root: HTMLElement) => {
  const button = root.querySelector("button") as HTMLButtonElement;
  const label = root.querySelector("[data-label]") as HTMLElement;
  const list = root.querySelector("[role=listbox]") as HTMLElement;
  const options = [...list.querySelectorAll<HTMLElement>("[role=option]")];
  let selected = 0;
  let active = 0;

  const highlight = (index: number) => {
    active = (index + options.length) % options.length;
    options.forEach((option, position) => option.toggleAttribute("data-active", position === active));
    list.setAttribute("aria-activedescendant", options[active].id);
  };

  const open = () => {
    list.hidden = false;
    button.setAttribute("aria-expanded", "true");
    highlight(selected);
    list.focus();
  };

  const close = () => {
    list.hidden = true;
    button.setAttribute("aria-expanded", "false");
  };

  const select = (index: number) => {
    selected = index;
    label.textContent = options[index].textContent;
    options.forEach((option, position) => option.setAttribute("aria-selected", String(position === index)));
  };

  const choose = (index: number) => {
    select(index);
    close();
    button.focus();
  };

  button.addEventListener("click", () => {
    if (list.hidden) {
      open();
    } else {
      close();
    }
  });

  button.addEventListener("keydown", (event) => {
    if (event.key === "ArrowDown" || event.key === "ArrowUp") {
      event.preventDefault();
      open();
    }
  });

  list.addEventListener("keydown", (event) => {
    if (event.key === "ArrowDown") {
      highlight(active + 1);
    } else if (event.key === "ArrowUp") {
      highlight(active - 1);
    } else if (event.key === "Home") {
      highlight(0);
    } else if (event.key === "End") {
      highlight(options.length - 1);
    } else if (event.key === "Enter" || event.key === " ") {
      choose(active);
    } else if (event.key === "Escape") {
      close();
      button.focus();
    } else {
      return;
    }
    event.preventDefault();
  });

  options.forEach((option, index) => {
    option.addEventListener("pointermove", () => highlight(index));
    option.addEventListener("click", () => choose(index));
  });

  root.addEventListener("focusout", (event) => {
    if (!(event.relatedTarget instanceof Node) || !root.contains(event.relatedTarget)) {
      close();
    }
  });

  button.addEventListener("pointerdown", (event) => {
    if (!list.hidden) {
      event.preventDefault();
    }
  });

  return {
    get value() {
      return options[selected].dataset.value ?? "";
    },
    set value(value: string) {
      const index = options.findIndex((option) => option.dataset.value === value);
      if (index !== -1) {
        select(index);
      }
    },
  };
};
