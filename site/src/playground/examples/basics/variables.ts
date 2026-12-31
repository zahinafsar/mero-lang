const language = "trust";
let count = 0;
count += 1;
console.log(language, count);

let size: string;
if (count > 10) {
  size = "large";
} else {
  size = "small";
}
console.log("size", size);

let level = 1;
{
  let level = 2;
  console.log("inside the block", level);
}
console.log("outside the block", level);
