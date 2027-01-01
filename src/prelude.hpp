#pragma once

namespace mero {

inline const char *preludePath = "<built-in>";

inline const char *preludeSource = R"mero(

export type TemplateStringsArray = readonly string[];

export class Error {
  name: string = "Error";
  readonly message: string;

  constructor(message: string = "") {
    this.message = copyErrorText(message);
  }
}

export class TypeError extends Error {
  constructor(message: string = "") {
    super(message);
    this.name = "TypeError";
  }
}

export class RangeError extends Error {
  constructor(message: string = "") {
    super(message);
    this.name = "RangeError";
  }
}

export class SyntaxError extends Error {
  constructor(message: string = "") {
    super(message);
    this.name = "SyntaxError";
  }
}

export class ReferenceError extends Error {
  constructor(message: string = "") {
    super(message);
    this.name = "ReferenceError";
  }
}

export class URIError extends Error {
  constructor(message: string = "") {
    super(message);
    this.name = "URIError";
  }
}

export class EvalError extends Error {
  constructor(message: string = "") {
    super(message);
    this.name = "EvalError";
  }
}

export interface Iterator<T, R = undefined> {
  next(): IteratorResult<T, R>;
}

export interface Iterable<T> {
  [Symbol.iterator](): Iterator<T>;
}

export interface IterableIterator<T> {
  next(): IteratorResult<T>;
  [Symbol.iterator](): IterableIterator<T>;
}

export class MapReader<K, V> {
  private map: Map<K, V>;
  private position: number32 = 0;
  private isOpen: boolean = true;

  constructor(map: Map<K, V>) {
    this.map = map;
    map.readers = map.readers + 1;
  }

  private advance(): number32 {
    if (!this.isOpen) {
      return -1;
    }
    const map = this.map;
    while (this.position < map.hashes.length) {
      const position = this.position;
      this.position = position + 1;
      if (map.hashes[position] !== 0) {
        return position;
      }
    }
    this.dispose();
    return -1;
  }

  dispose(): void {
    if (this.isOpen) {
      this.isOpen = false;
      this.map.readers = this.map.readers - 1;
    }
  }
}

export class MapEntries<K, V> {
  private reader: MapReader<K, V>;

  constructor(map: Map<K, V>) {
    this.reader = new MapReader<K, V>(map);
  }

  next(): IteratorResult<[K, V]> {
    const position = this.reader.advance();
    if (position < 0) {
      return { done: true, value: undefined };
    }
    const map = this.reader.map;
    return { done: false, value: [map.names[position], map.contents[position]] };
  }

  [Symbol.iterator](): MapEntries<K, V> {
    return this;
  }

  dispose(): void {
    free(this.reader);
  }
}

export class MapKeys<K, V> {
  private reader: MapReader<K, V>;

  constructor(map: Map<K, V>) {
    this.reader = new MapReader<K, V>(map);
  }

  next(): IteratorResult<K> {
    const position = this.reader.advance();
    if (position < 0) {
      return { done: true, value: undefined };
    }
    return { done: false, value: this.reader.map.names[position] };
  }

  [Symbol.iterator](): MapKeys<K, V> {
    return this;
  }

  dispose(): void {
    free(this.reader);
  }
}

export class MapValues<K, V> {
  private reader: MapReader<K, V>;

  constructor(map: Map<K, V>) {
    this.reader = new MapReader<K, V>(map);
  }

  next(): IteratorResult<V> {
    const position = this.reader.advance();
    if (position < 0) {
      return { done: true, value: undefined };
    }
    return { done: false, value: this.reader.map.contents[position] };
  }

  [Symbol.iterator](): MapValues<K, V> {
    return this;
  }

  dispose(): void {
    free(this.reader);
  }
}

export class Map<K, V> {
  private names: K[] = [];
  private contents: V[] = [];
  private hashes: unumber32[] = [];
  private slots: number32[] = [];
  private count: number = 0;
  private readers: number = 0;

  constructor(entries: ReadonlyArray<readonly [K, V]> | null = null) {
    if (entries !== null) {
      for (const entry of entries) {
        this.set(entry[0], entry[1]);
      }
    }
  }

  get size(): number {
    return this.count;
  }

  private find(key: K, hash: unumber32): number32 {
    if (this.slots.length === 0) {
      return -1;
    }
    const mask = unumber32(this.slots.length - 1);
    let position = (hash >>> 1) & mask;
    while (true) {
      const entry = this.slots[position];
      if (entry === 0) {
        return -1;
      }
      if (this.hashes[entry - 1] === hash && sameValue(this.names[entry - 1], key)) {
        return entry - 1;
      }
      position = (position + 1) & mask;
    }
  }

  private place(hash: unumber32, entry: number32): void {
    const mask = unumber32(this.slots.length - 1);
    let position = (hash >>> 1) & mask;
    while (this.slots[position] !== 0) {
      position = (position + 1) & mask;
    }
    this.slots[position] = entry;
  }

  private rebuild(): void {
    if (this.readers === 0 && this.count < this.names.length) {
      let kept = 0;
      for (let index = 0; index < this.names.length; index++) {
        if (this.hashes[index] !== 0) {
          this.names[kept] = this.names[index];
          this.contents[kept] = this.contents[index];
          this.hashes[kept] = this.hashes[index];
          kept++;
        }
      }
      while (this.names.length > kept) {
        this.names.pop();
        this.contents.pop();
        this.hashes.pop();
      }
    }
    let size = 8;
    while (size * 3 < (this.names.length + 1) * 8) {
      size = size * 2;
    }
    for (let index = 0; index < this.slots.length; index++) {
      this.slots[index] = 0;
    }
    while (this.slots.length < size) {
      this.slots.push(0);
    }
    for (let index = 0; index < this.names.length; index++) {
      if (this.hashes[index] !== 0) {
        this.place(this.hashes[index], number32(index + 1));
      }
    }
  }

  get(key: K): V | undefined {
    const position = this.find(key, hashValue(key));
    if (position < 0) {
      return undefined;
    }
    return this.contents[position];
  }

  has(key: K): boolean {
    return this.find(key, hashValue(key)) >= 0;
  }

  set(key: K, value: V): Map<K, V> {
    const hash = hashValue(key);
    const found = this.find(key, hash);
    if (found >= 0) {
      this.contents[found] = value;
      return this;
    }
    if ((this.names.length + 1) * 4 > this.slots.length * 3) {
      this.rebuild();
    }
    this.names.push(plainKey(key));
    this.contents.push(value);
    this.hashes.push(hash);
    this.place(hash, number32(this.names.length));
    this.count++;
    return this;
  }

  delete(key: K): boolean {
    const position = this.find(key, hashValue(key));
    if (position < 0) {
      return false;
    }
    this.hashes[position] = 0;
    this.count--;
    return true;
  }

  clear(): void {
    this.count = 0;
    for (let index = 0; index < this.hashes.length; index++) {
      this.hashes[index] = 0;
    }
    this.rebuild();
  }

  forEach(action: (value: V, key: K, map: Map<K, V>) => void): void {
    this.readers++;
    defer this.readers--;
    for (let index = 0; index < this.names.length; index++) {
      if (this.hashes[index] !== 0) {
        action(this.contents[index], this.names[index], this);
      }
    }
  }

  keys(): MapKeys<K, V> {
    return new MapKeys<K, V>(this);
  }

  values(): MapValues<K, V> {
    return new MapValues<K, V>(this);
  }

  entries(): MapEntries<K, V> {
    return new MapEntries<K, V>(this);
  }

  [Symbol.iterator](): MapEntries<K, V> {
    return new MapEntries<K, V>(this);
  }

  dispose(): void {
    free(this.names);
    free(this.contents);
    free(this.hashes);
    free(this.slots);
  }
}

export class Dictionary<V> {
  private items: Map<string, V> = new Map<string, V>();
  private numbers: number = 0;

  read(key: string): V | undefined {
    return this.items.get(key);
  }

  holds(key: string): boolean {
    return this.items.has(key);
  }

  put(key: string, value: V): void {
    const hash = hashValue(key);
    const found = this.items.find(key, hash);
    if (found >= 0) {
      this.items.contents[found] = value;
      return;
    }
    if (indexOfName(key) >= 0) {
      this.numbers++;
    }
    this.items.set(copyName(key), value);
  }

  copyFrom(other: Dictionary<V>, name: string): void {
    const found = other.items.find(name, hashValue(name));
    if (found >= 0) {
      this.put(name, other.items.contents[found]);
    }
  }

  drop(key: string): void {
    const found = this.items.find(key, hashValue(key));
    if (found < 0) {
      return;
    }
    const name = this.items.names[found];
    if (indexOfName(name) >= 0) {
      this.numbers--;
    }
    this.items.delete(name);
    free(name);
  }

  order(): string[] {
    const result: string[] = [];
    if (this.numbers > 0) {
      for (const name of this.items.keys()) {
        if (indexOfName(name) >= 0) {
          result.push(name);
        }
      }
      result.sort((left, right) => indexOfName(left) - indexOfName(right));
    }
    for (const name of this.items.keys()) {
      if (this.numbers === 0 || indexOfName(name) < 0) {
        result.push(name);
      }
    }
    return result;
  }

  contents(): V[] {
    const result: V[] = [];
    const names = this.order();
    for (const name of names) {
      result.push(this.items.contents[this.items.find(name, hashValue(name))]);
    }
    free(names);
    return result;
  }

  pairs(): [string, V][] {
    const result: [string, V][] = [];
    const names = this.order();
    for (const name of names) {
      result.push([name, this.items.contents[this.items.find(name, hashValue(name))]]);
    }
    free(names);
    return result;
  }

  dispose(): void {
    for (const name of this.items.keys()) {
      free(name);
    }
    free(this.items);
  }
}

function indexOfName(name: string): number {
  if (name.length === 0 || name.length > 10 || (name.length > 1 && name.charCodeAt(0) === 48)) {
    return -1;
  }
  let result = 0;
  for (let position = 0; position < name.length; position++) {
    const code = name.charCodeAt(position);
    if (code < 48 || code > 57) {
      return -1;
    }
    result = result * 10 + code - 48;
  }
  if (result > 4294967294) {
    return -1;
  }
  return result;
}

function copyName(name: string): string {
  return `${name}`;
}

export class SetEntries<T> {
  private items: MapKeys<T, boolean>;

  constructor(set: Set<T>) {
    this.items = set.items.keys();
  }

  next(): IteratorResult<[T, T]> {
    const step = this.items.next();
    if (step.done) {
      return { done: true, value: undefined };
    }
    return { done: false, value: [step.value, step.value] };
  }

  [Symbol.iterator](): SetEntries<T> {
    return this;
  }

  dispose(): void {
    free(this.items);
  }
}

export class Set<T> {
  private items: Map<T, boolean> = new Map<T, boolean>();

  constructor(values: ReadonlyArray<T> | null = null) {
    if (values !== null) {
      for (const value of values) {
        this.items.set(value, true);
      }
    }
  }

  get size(): number {
    return this.items.count;
  }

  add(value: T): Set<T> {
    this.items.set(value, true);
    return this;
  }

  has(value: T): boolean {
    return this.items.has(value);
  }

  delete(value: T): boolean {
    return this.items.delete(value);
  }

  clear(): void {
    this.items.clear();
  }

  forEach(action: (value: T, key: T, set: Set<T>) => void): void {
    for (const value of this.items.keys()) {
      action(value, value, this);
    }
  }

  union(other: Set<T>): Set<T> {
    const result = new Set<T>();
    for (const value of this) {
      result.add(value);
    }
    for (const value of other) {
      result.add(value);
    }
    return result;
  }

  intersection(other: Set<T>): Set<T> {
    const result = new Set<T>();
    for (const value of this) {
      if (other.has(value)) {
        result.add(value);
      }
    }
    return result;
  }

  difference(other: Set<T>): Set<T> {
    const result = new Set<T>();
    for (const value of this) {
      if (!other.has(value)) {
        result.add(value);
      }
    }
    return result;
  }

  isSubsetOf(other: Set<T>): boolean {
    for (const value of this) {
      if (!other.has(value)) {
        return false;
      }
    }
    return true;
  }

  isSupersetOf(other: Set<T>): boolean {
    return other.isSubsetOf(this);
  }

  isDisjointFrom(other: Set<T>): boolean {
    for (const value of this) {
      if (other.has(value)) {
        return false;
      }
    }
    return true;
  }

  keys(): MapKeys<T, boolean> {
    return this.items.keys();
  }

  values(): MapKeys<T, boolean> {
    return this.items.keys();
  }

  entries(): SetEntries<T> {
    return new SetEntries<T>(this);
  }

  [Symbol.iterator](): MapKeys<T, boolean> {
    return this.items.keys();
  }

  dispose(): void {
    free(this.items);
  }
}

export class Generator<T, R = undefined, N = undefined> {
  private frame: unumber64 = 0;
  private current: T | undefined = undefined;
  private result: R | undefined = undefined;
  private sent: N | undefined = undefined;
  private failure: Error | null = null;
  private isRunning: boolean = false;
  private isClosing: boolean = false;
  private isDone: boolean = false;

  next(value: N | undefined = undefined): IteratorResult<T, R | undefined> {
    if (this.isDone) {
      return { done: true, value: undefined };
    }
    this.sent = value;
    resumeGenerator(this);
    if (this.isDone) {
      return { done: true, value: this.result };
    }
    return { done: false, value: this.current as T };
  }

  return(value: R | undefined = undefined): IteratorResult<T, R | undefined> {
    this.close();
    return { done: true, value };
  }

  private close(): void {
    if (!this.isDone) {
      this.isClosing = true;
      closeGenerator(this);
    }
  }

  [Symbol.iterator](): Generator<T, R, N> {
    return this;
  }

  dispose(): void {
    this.close();
    destroyGenerator(this);
  }
}

export function collectValues<S, T>(source: S): T[] {
  const result: T[] = [];
  errdefer free(result);
  for (const value of source) {
    result.push(value);
  }
  return result;
}

export function consumeValues<S, T>(source: S): T[] {
  using owned = source;
  return collectValues<S, T>(owned);
}

export type Partial<T> = { [K in keyof T]?: T[K] };
export type Required<T> = { [K in keyof T]-?: T[K] };
export type Readonly<T> = { readonly [K in keyof T]: T[K] };
export type Pick<T, K extends keyof T> = { [P in K]: T[P] };
export type Exclude<T, U> = T extends U ? never : T;
export type Extract<T, U> = T extends U ? T : never;
export type Omit<T, K> = { [P in Exclude<keyof T, K>]: T[P] };
export type Record<K, V> = { [P in K]: V };
export type NonNullable<T> = Exclude<T, null | undefined>;
)mero";

}
