import "./loader";

const root = document.querySelector<HTMLElement>("[data-playground]") as HTMLElement;
const runButton = root.querySelector("[data-run]") as HTMLButtonElement;

const queueRun = () => {
  root.dataset.queued = "";
};

runButton.addEventListener("click", queueRun);

import("./main").then(() => runButton.removeEventListener("click", queueRun));
