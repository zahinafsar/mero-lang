console.log("a\tb");
console.log("one\ntwo");
console.log("back\\slash", "\"", '\'');
console.log("\x41\x7a", "\u0041", "\u{41}", "\u{1F600}" === "\uD83D\uDE00");
console.log("\xe9" === "\u00e9", "\u65e5");
console.log("\r" === "\x0d", "\b" === "\x08", "\v" === "\x0b", "\f" === "\x0c");
console.log("\0" === "\x00", "a\0b" === "a", "a\0b" === "a\0c");
console.log("\q\/");
console.log("ab\
cd");
