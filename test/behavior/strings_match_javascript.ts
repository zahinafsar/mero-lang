using arena = createArena();
const previous = setAllocator(arena);
defer setAllocator(previous);
const s: string = "Hé😀llo, Wörld";
for (let i = -3; i < 16; i++) {
  console.log(i, s.codePointAt(i), s.charCodeAt(i), s.lastIndexOf("l", i), s.startsWith("l", i), s.endsWith("l", i), s.includes("o", i), s.indexOf("o", i));
  if (i !== 2 && i !== 3) {
    console.log(s.charAt(i), s.at(i), `[${s.substring(i)}] [${s.substring(4, i)}] [${s.substr(i, 2)}] [${s.slice(i)}]`);
  }
}
console.log("ß ŉ ﬁ ΐ ὈΔΥΣΣΕΎΣ İ ǆ".toUpperCase(), "ÀÉÎ ΑΣ ΣΑΣ. İI Ω".toLowerCase(), "abc".toUpperCase(), "ABC".toLowerCase());
console.log("5".padStart(3, "0"), "5".padEnd(6, "ab😀"), "abc".padStart(2), "abc".padStart(10, "é12"), "x".padEnd(3) + "|");
console.log("ab".repeat(3), "é".repeat(2).length, "x".repeat(0) + "|", "abc".concat("d", "e"), "abc".concat());
console.log("\u0041\u030A".normalize() === "Å", "각".normalize("NFD").length, "é".normalize("NFD").length);
console.log("  a b\t".trimStart() + "|", "  a b\u00a0".trimEnd() + "|", "  a ".trim() + "|");
console.log("a,b,c".split(",", 2).join("|"), "a,b,c".split(",", 0).length, "abc".split("").join("-"), [..."a😀é"].join("-"));
console.log(String.fromCharCode(72, 105, 0xd83d, 0xde00), String.fromCodePoint(128512, 97), String.fromCharCode(233).length);
console.log("a-b_c".toUpperCase().split("-").join("+").toLowerCase().includes("b_c"), " X y ".trim().toLowerCase().slice(0, 1).toUpperCase());
const words = ["pear", "Apple", "fig", "äpple", "Zoo", "zoo", "résumé", "resume", "Resume", "10", "9", "a-b", "ab", "a b", "_x", "ß", "ss", "æ", "ae"];
words.sort((a, b) => a.localeCompare(b));
console.log(words.join(" "));
console.log("a10".localeCompare("a9", "en", { numeric: true }), "a".localeCompare("Á", "en", { sensitivity: "base" }), "a".localeCompare("A"), "b".localeCompare("a"));
const list: number[] = [1.005, 0.5, 1.5, 2.5, -2.5, 1e21, 123.456, 0.000001234, -1.45, 1234.5678, 0, 1e-7, 10.235, 99.995, 5e-324, 1.7976931348623157e308, 25, 0.1];
for (const x of list) {
  console.log(x.toFixed(), x.toFixed(2), x.toFixed(10), x.toPrecision(3), x.toPrecision(), x.toPrecision(1), x.toPrecision(21), x.toExponential(), x.toExponential(2), x.toString(2), x.toString(16), x.toString(36), x.toString());
}
console.log(parseInt("42px"), parseInt("0x1f"), parseInt("101", 2), parseInt("zz", 36), parseInt(""), parseInt(" -7.9"), parseInt("9007199254740993"), parseInt("123456789012345678901234567890"), parseInt("z", 37));
console.log(parseFloat("3.14abc"), parseFloat(".5"), parseFloat("-.5e-2x"), parseFloat("-Infinityx"), parseFloat("e5"), parseFloat("1e"), parseFloat("1.2.3"));
console.log(Number.isInteger(5), Number.isInteger(5.5), Number.isSafeInteger(2 ** 53), Number.isNaN(NaN), Number.isFinite(Infinity), isNaN(1), isFinite(1));
console.log(Number.EPSILON, Number.MAX_SAFE_INTEGER, Number.MIN_SAFE_INTEGER, Number.MAX_VALUE, Number.MIN_VALUE, Number.POSITIVE_INFINITY, Number.NEGATIVE_INFINITY);
