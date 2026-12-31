import { memcpy, memset, mixed, inner } from "c:c";

declare module "c:c" {
  interface inner {
    tag: unumber8;
    size: number64;
  }
  interface mixed {
    flag: boolean;
    small: number16;
    wide: number;
    nested: inner;
    list: FixedArray<number32, 3>;
    last: unumber8;
    next: Pointer<mixed> | null;
  }
  function memcpy(target: Pointer<void>, source: Pointer<void>, size: CSize): Pointer<void>;
  function memset(target: Pointer<void>, value: number32, size: CSize): Pointer<void>;
}

using pair = new Pointer<mixed>(2);
const size = unumber32(pair.offset(1).address - pair.address);
console.log("size", size);
pair.value.flag = true;
pair.value.small = -7;
pair.value.wide = 2.25;
pair.value.nested.tag = 200;
pair.value.nested.size = 9000000000;
pair.value.list[1] = 5;
pair.value.list[2] += 6;
pair.value.last = 1;
pair.value.next = pair.offset(1);

const bytes = pair.cast<unumber8>();
console.log(bytes[0], pair.cast<number16>()[1], pair.cast<number>()[1], bytes[16], pair.cast<number64>()[3]);
console.log(pair.cast<number32>()[9], pair.cast<number32>()[10], bytes[44]);

memcpy(pair.offset(1), pair, size);
const next = pair.value.next;
if (next !== null) {
  console.log(next.value.nested.size, next.value.list[2], next.value.wide);
  next.value.nested = pair.value.nested;
  next.value.nested.tag++;
  console.log(next.value.nested.tag, pair.value.nested.tag);
}
memset(pair, 0, size);
console.log(pair.value.flag, pair.value.next === null, pair[1].flag);
