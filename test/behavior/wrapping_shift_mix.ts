let hash: unumber32 = 2166136261;
hash = hash ^ 97;
hash = hash << 5 | hash >> 27;
console.log(hash > 0);
let bits: unumber8 = 1;
bits = bits << 7;
console.log(bits, bits >> 7, bits << 1);
