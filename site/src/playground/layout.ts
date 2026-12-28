const root = document.querySelector<HTMLElement>("[data-playground]") as HTMLElement;
const sidebar = root.querySelector<HTMLElement>("[data-sidebar]") as HTMLElement;
const explorerButton = root.querySelector<HTMLElement>("[data-explorer]") as HTMLElement;

const showExplorer = (isShown: boolean) => {
  root.toggleAttribute("data-collapsed", !isShown);
  explorerButton.setAttribute("aria-pressed", String(isShown));
};

explorerButton.addEventListener("click", () => showExplorer(root.hasAttribute("data-collapsed")));

const narrow = matchMedia("(max-width: 45rem)");

const fitExplorer = () => showExplorer(!narrow.matches);

narrow.addEventListener("change", fitExplorer);
fitExplorer();

sidebar.addEventListener("click", (event) => {
  const isChoice = event.target instanceof Element && event.target.closest(".ide-row:not([aria-expanded])") !== null;
  if (narrow.matches && isChoice) {
    showExplorer(false);
  }
});

const clamp = (value: number, low: number, high: number) => Math.min(Math.max(value, low), high);

const resizeSide = (width: number) => {
  root.style.setProperty("--side", `${clamp(width, 140, innerWidth * 0.5)}px`);
};

const terminal = root.querySelector<HTMLElement>(".ide-terminal") as HTMLElement;

const resizeTerminal = (height: number) => {
  const available = (terminal.parentElement as HTMLElement).clientHeight;
  root.style.setProperty("--terminal", `${clamp(height, 80, available - 120)}px`);
};

for (const splitter of root.querySelectorAll<HTMLElement>("[data-splitter]")) {
  const isSide = splitter.dataset.splitter === "side";
  splitter.addEventListener("pointerdown", (event) => {
    event.preventDefault();
    splitter.setPointerCapture(event.pointerId);
  });
  splitter.addEventListener("pointermove", (event) => {
    if (!splitter.hasPointerCapture(event.pointerId)) {
      return;
    }
    if (isSide) {
      resizeSide(event.clientX - sidebar.getBoundingClientRect().left);
    } else {
      resizeTerminal(terminal.getBoundingClientRect().bottom - event.clientY);
    }
  });
  splitter.addEventListener("keydown", (event) => {
    if (isSide && event.key === "ArrowLeft") {
      resizeSide(sidebar.offsetWidth - 20);
    } else if (isSide && event.key === "ArrowRight") {
      resizeSide(sidebar.offsetWidth + 20);
    } else if (!isSide && event.key === "ArrowUp") {
      resizeTerminal(terminal.offsetHeight + 20);
    } else if (!isSide && event.key === "ArrowDown") {
      resizeTerminal(terminal.offsetHeight - 20);
    } else {
      return;
    }
    event.preventDefault();
  });
}
