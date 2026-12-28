type Result =
  | { kind: "found"; value: number }
  | { kind: "missing"; key: string };

function show(result: Result) {
  if (result.kind === "found") {
    console.log("found", result.value);
  } else {
    console.log("nothing for", result.key);
  }
}

using scores = new Map<string, number>();
scores.set("ada", 36);

for (const key of ["ada", "alan"]) {
  const value = scores.get(key);
  if (value === undefined) {
    using result: Result = { kind: "missing", key };
    show(result);
  } else {
    using result: Result = { kind: "found", value };
    show(result);
  }
}
