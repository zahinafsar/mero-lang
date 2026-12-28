class ParseError extends Error {}

function parseAge(text: string): number {
  const age = Number(text);
  if (!(age >= 0)) {
    throw new ParseError(`"${text}" is not an age`);
  }
  return age;
}

using inputs = ["42", "soon"];
for (const input of inputs) {
  try {
    console.log("age", parseAge(input));
  } catch (error) {
    console.log("could not read it:", error.message);
  } finally {
    console.log("checked", input);
  }
}
