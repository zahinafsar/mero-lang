class NotFound extends Error {
  constructor(public id: number) {
    super("not found");
    this.name = "NotFound";
  }
}

function load(id: number): string {
  if (id > 10) {
    throw new NotFound(id);
  }
  return "item";
}

try {
  console.log(load(5));
  console.log(load(50));
} catch (error) {
  if (error instanceof NotFound) {
    console.log(error.name, error.id);
  } else {
    throw error;
  }
}
