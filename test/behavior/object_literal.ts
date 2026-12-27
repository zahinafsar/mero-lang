using point = { x: 1, y: 2.5, name: "p", ok: true };
console.log(point.x, point.y, point.name, point.ok);
const same = point;
same.x = 10;
point.y += 0.5;
point.x++;
--same.x;
point.name += "!";
console.log(point.x, same.y, point.name, same === point, same !== point);
free(point.name);
const x = 5;
const label = "short";
using short = { x, label, "quoted": 7 };
console.log(short.x, short.label, short.quoted);
using other = { x: 5, label: "short", quoted: 7 };
console.log(short === other);
if (short) {
  console.log("an object is truthy");
}
console.log(!short, short.x > 4 && short.label === "short");
