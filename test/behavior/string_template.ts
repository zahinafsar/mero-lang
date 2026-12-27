const name = "Ada";
const count: number32 = 3;
console.log(`plain`, ``, `${name}`, `${count} items`);
console.log(`${name} has ${count + 1} of ${count / 2 * 4}, ${true}`);
console.log(`nested ${`inner ${count} ${"}"}`} end`);
console.log(`escaped \` \${name} \\ $ {x} $5`);
console.log(`two
lines`);
using saved = `${count}-${name}`;
console.log(saved, saved.length);
console.log(`${1}${2}` + `${3}`);
