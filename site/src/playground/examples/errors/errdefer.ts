function build(fails: boolean): number[] {
  const list = [1, 2, 3];
  errdefer {
    console.log("freed because of the error");
    free(list);
  }
  if (fails) {
    throw new Error("could not build the list");
  }
  return list;
}

using list = build(false);
console.log("length", list.length);

try {
  using broken = build(true);
  console.log(broken.length);
} catch (error) {
  console.log(error.message);
}
