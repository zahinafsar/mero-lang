declare function copyText(text: string): string;
declare function panicWith(message: string): never;
declare function compilePattern(source: string, flags: string): unumber64;
declare function findPatternProblem(): string;
declare function freePattern(handle: unumber64): void;
declare function matchPattern(handle: unumber64, text: string, from: number): boolean;
declare function matchStart(handle: unumber64, group: number32): number32;
declare function matchEnd(handle: unumber64, group: number32): number32;
declare function patternGroups(handle: unumber64): number32;
declare function findGroup(handle: unumber64, name: string): number32;
declare function nextPosition(text: string, position: number): number;
declare function replacePattern(handle: unumber64, text: string, replacement: string, replacesAll: boolean): string;

export class RegExpMatch {
  readonly index: number;
  readonly input: string;
  private pattern: RegExp;
  private starts: number32[] = [];
  private ends: number32[] = [];

  constructor(pattern: RegExp, input: string) {
    this.pattern = pattern;
    this.input = input;
    const count = patternGroups(pattern.handle);
    for (let group: number32 = 0; group < count; group++) {
      const start = matchStart(pattern.handle, group);
      this.starts.push(start);
      if (start < 0) {
        this.ends.push(-1);
      } else {
        this.ends.push(matchEnd(pattern.handle, group));
      }
    }
    this.index = this.starts[0];
  }

  get length(): number {
    return this.starts.length;
  }

  at(group: number): string | undefined {
    if (!(group >= 0 && group < this.starts.length)) {
      return undefined;
    }
    const start = this.starts[group];
    if (start < 0) {
      return undefined;
    }
    return this.input.slice(start, this.ends[group]);
  }

  group(name: string): string | undefined {
    return this.at(findGroup(this.pattern.handle, name));
  }

  groupAt(group: number): string {
    const found = this.at(group);
    if (found === undefined) {
      panicWith("this group took no part in the match, so check it with at(...) first");
    }
    return found;
  }

  dispose(): void {
    free(this.starts);
    free(this.ends);
  }
}

export class RegExp {
  readonly source: string;
  readonly flags: string;
  lastIndex: number = 0;
  private handle: unumber64;

  constructor(source: string, flags: string = "") {
    this.handle = compilePattern(source, flags);
    if (this.handle === 0) {
      const problem = findPatternProblem();
      defer free(problem);
      throw new Error(`the regular expression '${source}' is not valid: ${problem}`);
    }
    this.source = copyText(source);
    this.flags = copyText(flags);
  }

  get global(): boolean {
    return this.flags.includes("g");
  }

  get ignoreCase(): boolean {
    return this.flags.includes("i");
  }

  get multiline(): boolean {
    return this.flags.includes("m");
  }

  get dotAll(): boolean {
    return this.flags.includes("s");
  }

  get sticky(): boolean {
    return this.flags.includes("y");
  }

  private advance(text: string): boolean {
    if (!this.global && !this.sticky) {
      return matchPattern(this.handle, text, 0);
    }
    if (!matchPattern(this.handle, text, this.lastIndex)) {
      this.lastIndex = 0;
      return false;
    }
    this.lastIndex = matchEnd(this.handle, 0);
    return true;
  }

  test(text: string): boolean {
    return this.advance(text);
  }

  exec(text: string): RegExpMatch | null {
    if (!this.advance(text)) {
      return null;
    }
    return new RegExpMatch(this, text);
  }

  toString(): string {
    return `/${this.source}/${this.flags}`;
  }

  dispose(): void {
    free(this.source);
    free(this.flags);
    if (this.handle !== 0) {
      freePattern(this.handle);
    }
  }
}

export class RegExpMatches {
  private pattern: RegExp;
  private text: string;
  private position: number;
  private current: RegExpMatch | null = null;

  constructor(pattern: RegExp, text: string) {
    this.pattern = pattern;
    this.text = text;
    this.position = pattern.lastIndex;
  }

  next(): IteratorResult<RegExpMatch> {
    if (this.current !== null) {
      free(this.current);
      this.current = null;
    }
    if (!matchPattern(this.pattern.handle, this.text, this.position)) {
      this.position = this.text.length + 1;
      return { done: true, value: undefined };
    }
    const match = new RegExpMatch(this.pattern, this.text);
    this.current = match;
    this.position = positionAfter(this.pattern, this.text);
    return { done: false, value: match };
  }

  [Symbol.iterator](): RegExpMatches {
    return this;
  }

  dispose(): void {
    if (this.current !== null) {
      free(this.current);
    }
  }
}

function positionAfter(pattern: RegExp, text: string): number {
  const end = matchEnd(pattern.handle, 0);
  if (end === matchStart(pattern.handle, 0)) {
    return nextPosition(text, end);
  }
  return end;
}

export function matchFirst(text: string, pattern: RegExp): RegExpMatch | null {
  if (pattern.global) {
    panicWith("match with a 'g' flag needs a regular expression written in the call, so use matchAll here");
  }
  return pattern.exec(text);
}

export function matchText(text: string, pattern: RegExp): string[] | null {
  const found: string[] = [];
  let position = 0;
  while (matchPattern(pattern.handle, text, position)) {
    found.push(text.slice(matchStart(pattern.handle, 0), matchEnd(pattern.handle, 0)));
    position = positionAfter(pattern, text);
  }
  if (found.length === 0) {
    free(found);
    return null;
  }
  return found;
}

export function matchAll(text: string, pattern: RegExp): RegExpMatches {
  if (!pattern.global) {
    panicWith("matchAll needs a regular expression with the 'g' flag");
  }
  return new RegExpMatches(pattern, text);
}

export function search(text: string, pattern: RegExp): number {
  if (!matchPattern(pattern.handle, text, 0)) {
    return -1;
  }
  return matchStart(pattern.handle, 0);
}

export function splitPattern(text: string, pattern: RegExp): string[] {
  const parts: string[] = [];
  if (text === "") {
    if (!matchPattern(pattern.handle, text, 0)) {
      parts.push(text);
    }
    return parts;
  }
  let start = 0;
  let position = 0;
  while (position < text.length && matchPattern(pattern.handle, text, position)) {
    const found = matchStart(pattern.handle, 0);
    const end = matchEnd(pattern.handle, 0);
    if (found >= text.length) {
      break;
    }
    if (end === start) {
      position = nextPosition(text, position);
      continue;
    }
    if (end === found && found === position && position === start) {
      position = nextPosition(text, position);
      continue;
    }
    parts.push(text.slice(start, found));
    const count = patternGroups(pattern.handle);
    for (let group: number32 = 1; group < count; group++) {
      const from = matchStart(pattern.handle, group);
      if (from < 0) {
        parts.push("");
      } else {
        parts.push(text.slice(from, matchEnd(pattern.handle, group)));
      }
    }
    start = end;
    position = end;
  }
  parts.push(text.slice(start));
  return parts;
}

export function replaceText(text: string, pattern: RegExp, replacement: string): string {
  return replacePattern(pattern.handle, text, replacement, pattern.global);
}

export function replaceEvery(text: string, pattern: RegExp, replacement: string): string {
  if (!pattern.global) {
    panicWith("replaceAll needs a regular expression with the 'g' flag");
  }
  return replacePattern(pattern.handle, text, replacement, true);
}

export type Replacer = (
  found: string,
  first: string,
  second: string,
  third: string,
  fourth: string,
  fifth: string,
  sixth: string,
  seventh: string,
  eighth: string,
  ninth: string,
) => string;

function callReplacer(arena: Allocator, replacer: Replacer, found: string, groups: string[]): string {
  const outer = setAllocator(arena);
  defer setAllocator(outer);
  return replacer(
    found,
    groups[0],
    groups[1],
    groups[2],
    groups[3],
    groups[4],
    groups[5],
    groups[6],
    groups[7],
    groups[8],
  );
}

export function replaceWith(text: string, pattern: RegExp, replacer: Replacer): string {
  const parts: string[] = [];
  defer free(parts);
  const groups: string[] = ["", "", "", "", "", "", "", "", ""];
  defer free(groups);
  const arena = createArena();
  defer free(arena);
  const isGlobal = pattern.global;
  let start = 0;
  let position = 0;
  while (matchPattern(pattern.handle, text, position)) {
    const found = matchStart(pattern.handle, 0);
    const end = matchEnd(pattern.handle, 0);
    const count = patternGroups(pattern.handle);
    for (let group: number32 = 1; group < count && group <= 9; group++) {
      const from = matchStart(pattern.handle, group);
      if (from < 0) {
        groups[group - 1] = "";
      } else {
        groups[group - 1] = text.slice(from, matchEnd(pattern.handle, group));
      }
    }
    position = positionAfter(pattern, text);
    parts.push(text.slice(start, found));
    parts.push(callReplacer(arena, replacer, text.slice(found, end), groups));
    start = end;
    if (!isGlobal) {
      break;
    }
  }
  parts.push(text.slice(start));
  return parts.join("");
}

export function replaceAllText(text: string, search: string, replacement: string): string {
  if (search === "" || replacement.includes("$")) {
    const pattern = literalPattern(search);
    defer freePattern(pattern);
    return replacePattern(pattern, text, replacement, true);
  }
  const parts = text.split(search);
  defer free(parts);
  return parts.join(replacement);
}

function literalPattern(text: string): unumber64 {
  using special = new RegExp("[\\\\^$.*+?()[\\]{}|/]", "g");
  const source = replacePattern(special.handle, text, "\\$&", true);
  defer free(source);
  return compilePattern(source, "");
}
