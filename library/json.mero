declare function panicWith(message: string): never;
declare function jsonSchema(): string;
declare function openDocument(text: string, schema: string, type: number32): unumber64;
declare function closeDocument(document: unumber64): void;
declare function findJsonProblem(): string;
declare function nodeKind(document: unumber64, node: number32): number32;
declare function nodeCount(document: unumber64, node: number32): number32;
declare function nextNode(document: unumber64, node: number32): number32;
declare function isSkipped(document: unumber64, node: number32): boolean;
declare function choiceOf(document: unumber64, node: number32): number32;
declare function entryOf(document: unumber64, node: number32): number32;
declare function memberAt(document: unumber64, node: number32, field: number32): number32;
declare function readText(document: unumber64, node: number32): string;
declare function readNumber(document: unumber64, node: number32): number;
declare function readInteger(document: unumber64, node: number32): number64;
declare function readUnsigned(document: unumber64, node: number32): unumber64;
declare function readBoolean(document: unumber64, node: number32): boolean;
declare function openJson(width: number, indent: string): unumber64;
declare function closeJson(writer: unumber64): string;
declare function openList(writer: unumber64, isObject: boolean): void;
declare function closeList(writer: unumber64, isObject: boolean): void;
declare function putName(writer: unumber64, name: string): void;
declare function putText(writer: unumber64, text: string): void;
declare function putNumber(writer: unumber64, value: number): void;
declare function putInteger(writer: unumber64, value: number64): void;
declare function putUnsigned(writer: unumber64, value: unumber64): void;
declare function putBoolean(writer: unumber64, value: boolean): void;
declare function putNull(writer: unumber64): void;

export class JsonError extends Error {
  constructor(message: string = "") {
    super(message);
    this.name = "JsonError";
  }
}

export type JsonKind = "null" | "boolean" | "number" | "string" | "array" | "object";

export class JsonValue {
  readonly kind: JsonKind = "null";
  private text: string = "";
  private number: number = 0;
  readonly items: JsonValue[] = [];
  readonly names: string[] = [];

  private constructor(document: unumber64, node: number32) {
    const kind = nodeKind(document, node);
    if (kind === 1 || kind === 2) {
      this.kind = "boolean";
      if (kind === 1) {
        this.number = 1;
      }
    } else if (kind === 3) {
      this.kind = "number";
      this.number = readNumber(document, node);
    } else if (kind === 4) {
      this.kind = "string";
      this.text = readText(document, node);
    } else if (kind === 5) {
      this.kind = "array";
    } else if (kind === 6) {
      this.kind = "object";
    }
    const count = nodeCount(document, node);
    let child: number32 = node + 1;
    for (let index: number32 = 0; index < count; index++) {
      if (kind === 5) {
        this.items.push(new JsonValue(document, child));
        child = nextNode(document, child);
        continue;
      }
      if (!isSkipped(document, child)) {
        this.names.push(readText(document, child));
        this.items.push(new JsonValue(document, child + 1));
      }
      child = nextNode(document, child + 1);
    }
  }

  get length(): number {
    return this.items.length;
  }

  get isNull(): boolean {
    return this.kind === "null";
  }

  has(name: string): boolean {
    return this.get(name) !== undefined;
  }

  get(name: string): JsonValue | undefined {
    for (let index = 0; index < this.names.length; index++) {
      if (this.names[index] === name) {
        return this.items[index];
      }
    }
    return undefined;
  }

  at(index: number): JsonValue | undefined {
    if (!(index >= 0 && index < this.items.length)) {
      return undefined;
    }
    return this.items[index];
  }

  private require(kind: JsonKind): void {
    if (this.kind !== kind) {
      throw new JsonError(`this JSON value is '${this.kind}', not '${kind}'`);
    }
  }

  asString(): string {
    this.require("string");
    return this.text;
  }

  asNumber(): number {
    this.require("number");
    return this.number;
  }

  asBoolean(): boolean {
    this.require("boolean");
    return this.number === 1;
  }

  private write(writer: unumber64): void {
    if (this.kind === "null") {
      putNull(writer);
    } else if (this.kind === "boolean") {
      putBoolean(writer, this.number === 1);
    } else if (this.kind === "number") {
      putNumber(writer, this.number);
    } else if (this.kind === "string") {
      putText(writer, this.text);
    } else {
      const isObject = this.kind === "object";
      openList(writer, isObject);
      for (let index = 0; index < this.items.length; index++) {
        if (isObject) {
          putName(writer, this.names[index]);
        }
        this.items[index].write(writer);
      }
      closeList(writer, isObject);
    }
  }

  toString(): string {
    const writer = openJson(0, "");
    this.write(writer);
    return closeJson(writer);
  }

  dispose(): void {
    free(this.text);
    for (const name of this.names) {
      free(name);
    }
    for (const item of this.items) {
      free(item);
    }
    free(this.names);
    free(this.items);
  }
}

function openChecked(text: string, type: number32): unumber64 {
  const document = openDocument(text, jsonSchema(), type);
  if (document === 0) {
    const problem = findJsonProblem();
    defer free(problem);
    throw new JsonError(problem);
  }
  return document;
}

export function parse(text: string): JsonValue {
  panicWith("internal: JSON.parse was not prepared");
}

export function stringify(value: JsonValue, width: number = 0, indent: string = ""): string {
  panicWith("internal: JSON.stringify was not prepared");
}
