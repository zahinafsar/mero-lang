const count: number32 = 3;
using label = `count: ${count}, half: ${1.5}`;
console.log(label);

const line = "  ada,alan,grace  ";
using names = line.trim().split(",");
console.log(names.length, names[1]);
using joined = names.join(" and ");
console.log(joined);

console.log(line.includes("alan"), line.indexOf("ada"));
console.log("trust".slice(1, 3), "trust".startsWith("tr"));

for (const letter of "aé") {
  console.log(letter);
}

console.log(Number("4.50") + 1);
