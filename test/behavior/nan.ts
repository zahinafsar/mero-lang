let nan = NaN;
console.log(nan, -nan);
console.log(nan === nan, nan !== nan);
console.log(nan < 1, nan > 1, nan <= 1, nan >= 1);
console.log(nan + 1, Infinity - Infinity, 0 * Infinity);
console.log(Infinity > 1e308, -Infinity < 0, Infinity === Infinity);
if (nan) {
  console.log("truthy");
} else {
  console.log("falsy");
}
