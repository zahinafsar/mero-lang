type number8 = number;
type number16 = number;
type number32 = number;
type number64 = number;
type unumber8 = number;
type unumber16 = number;
type unumber32 = number;
type unumber64 = number;
type float32 = number;

declare function number8(value: number | boolean): number8;
declare function number16(value: number | boolean): number16;
declare function number32(value: number | boolean): number32;
declare function number64(value: number | boolean): number64;
declare function unumber8(value: number | boolean): unumber8;
declare function unumber16(value: number | boolean): unumber16;
declare function unumber32(value: number | boolean): unumber32;
declare function unumber64(value: number | boolean): unumber64;
declare function float32(value: number | boolean): float32;

interface Slice<T> {
  readonly length: number;
  [index: number]: T;
  view(start?: number, end?: number): Slice<T>;
  join(separator?: string): string;
  [Symbol.iterator](): IterableIterator<T>;
}

interface FixedArray<T, Length extends number> extends Slice<T> {
  readonly length: Length;
}

declare const FixedArray: new <T, Length extends number>() => FixedArray<T, Length>;

interface Array<T> {
  view(start?: number, end?: number): Slice<T>;
}

interface Allocator {
  readonly allocator: unique symbol;
}

declare function free(value: string | Allocator | readonly unknown[]): void;
declare function createArena(): Allocator;
declare function resetArena(arena: Allocator): void;
declare function getAllocator(): Allocator;
declare function setAllocator(allocator: Allocator): Allocator;
