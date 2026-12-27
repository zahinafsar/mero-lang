document.addEventListener("click", async (event) => {
  if (!(event.target instanceof Element)) {
    return;
  }
  const button = event.target.closest<HTMLElement>("[data-copy]");
  if (button === null || button.dataset.copy === undefined) {
    return;
  }
  await navigator.clipboard.writeText(button.dataset.copy);
  button.dataset.copied = "true";
  setTimeout(() => {
    delete button.dataset.copied;
  }, 1500);
});
