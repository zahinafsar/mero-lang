export const createTerminal = (body: HTMLElement, onCommand: (command: string) => void, onInterrupt: () => void) => {
  const output = body.querySelector("[data-output]") as HTMLElement;
  const prompt = body.querySelector("[data-prompt]") as HTMLFormElement;
  const input = prompt.querySelector("input") as HTMLInputElement;
  const past: string[] = [];
  let position = 0;

  const scrollToEnd = () => {
    body.scrollTop = body.scrollHeight;
  };

  const print = (text: string, kind = "stdout") => {
    const isAtEnd = body.scrollTop + body.clientHeight >= body.scrollHeight - 8;
    const last = output.lastElementChild;
    if (last instanceof HTMLElement && last.dataset.kind === kind) {
      last.append(text);
    } else {
      const part = document.createElement("span");
      part.dataset.kind = kind;
      part.append(text);
      output.append(part);
    }
    if (isAtEnd) {
      scrollToEnd();
    }
  };

  const startLine = () => {
    const text = output.lastElementChild?.lastChild?.textContent ?? "";
    if (text !== "" && !text.endsWith("\n")) {
      print("\n");
    }
  };

  const echo = (command: string) => {
    startLine();
    print(`$ ${command}\n`, "command");
    scrollToEnd();
  };

  const setBusy = (isBusy: boolean) => {
    const hadFocus = document.activeElement === input || document.activeElement === body;
    prompt.hidden = isBusy;
    if (isBusy) {
      if (hadFocus) {
        body.focus();
      }
      return;
    }
    startLine();
    scrollToEnd();
    if (hadFocus) {
      input.focus({ preventScroll: true });
    }
  };

  const clear = () => output.replaceChildren();

  prompt.addEventListener("submit", (event) => {
    event.preventDefault();
    const command = input.value.trim();
    input.value = "";
    if (command !== "" && command !== past.at(-1)) {
      past.push(command);
    }
    position = past.length;
    onCommand(command);
  });

  input.addEventListener("keydown", (event) => {
    if (event.key === "ArrowUp") {
      position = Math.max(position - 1, 0);
    } else if (event.key === "ArrowDown") {
      position = Math.min(position + 1, past.length);
    } else {
      return;
    }
    event.preventDefault();
    input.value = past[position] ?? "";
  });

  body.tabIndex = -1;
  body.addEventListener("keydown", (event) => {
    if (event.ctrlKey && event.key === "c" && prompt.hidden) {
      event.preventDefault();
      onInterrupt();
    }
  });
  body.addEventListener("click", () => {
    if (getSelection()?.isCollapsed && !prompt.hidden) {
      input.focus({ preventScroll: true });
    }
  });

  return { clear, echo, print, setBusy };
};
