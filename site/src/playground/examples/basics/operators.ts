const flags: number32 = 0b1010;
console.log("and", flags & 0b0110);
console.log("or", flags | 0b0101);
console.log("xor", flags ^ 0b1111);
console.log("shift", flags << 2, flags >> 1);

console.log("power", 2 ** 10);
console.log("compare", 3 > 2, 3 === 4, "a" < "b");
console.log("logic", true && false, true || false, !true);

const count: number32 = 0;
console.log("fallback", count || 10);

const age = 20;
console.log(age >= 18 ? "adult" : "child");
