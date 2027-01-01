const list = [3, 1, 3, 2];
console.log(new Date(0).getTime(), new Date(0).toISOString());
console.log(new Set(list).size);
console.log(new Set(list).has(3));
console.log([...new Set(list)].length);
const unique = [...new Set(list)];
console.log(unique);
free(unique);
console.log(Array.from(new Set(list)).join("-"));
console.log(new URLSearchParams("a=1&b=2").toString());
console.log(new TextDecoder().decode(new TextEncoder().encode("hé")));
console.log(new Map<string, number>([["a", 1]]).get("a"));
for (const [k, v] of new URLSearchParams("x=1")) { console.log(k, v); }
free(list);
