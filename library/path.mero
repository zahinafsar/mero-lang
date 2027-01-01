declare function copyText(text: string): string;
declare function normalizePath(path: string): string;
declare function findCurrentDirectory(): string;
declare function onWindows(): boolean;

export const separator = "/";

function isSeparator(code: number): boolean {
  return code === 47 || (code === 92 && onWindows());
}

function driveLength(path: string): number {
  if (path.length >= 2 && path.charCodeAt(1) === 58 && onWindows()) {
    return 2;
  }
  return 0;
}

function rootLength(path: string): number {
  const drive = driveLength(path);
  if (path.length > drive && isSeparator(path.charCodeAt(drive))) {
    return drive + 1;
  }
  return drive;
}

function trimmedEnd(path: string): number {
  const root = rootLength(path);
  let end = path.length;
  while (end > root && isSeparator(path.charCodeAt(end - 1))) {
    end--;
  }
  return end;
}

function nameStart(path: string, end: number): number {
  const root = rootLength(path);
  let position = end;
  while (position > root && !isSeparator(path.charCodeAt(position - 1))) {
    position--;
  }
  return position;
}

export function isAbsolute(path: string): boolean {
  return rootLength(path) > driveLength(path);
}

export function basename(path: string, suffix: string = ""): string {
  const end = trimmedEnd(path);
  const name = path.slice(nameStart(path, end), end);
  if (suffix !== "" && name !== suffix && name.endsWith(suffix)) {
    return name.slice(0, name.length - suffix.length);
  }
  return name;
}

export function dirname(path: string): string {
  const start = nameStart(path, trimmedEnd(path));
  if (start === 0) {
    return ".";
  }
  return path.slice(0, trimmedEnd(path.slice(0, start)));
}

export function extname(path: string): string {
  const name = basename(path);
  let position = name.length - 1;
  while (position > 0 && name.charCodeAt(position) !== 46) {
    position--;
  }
  if (position <= 0 || name === "..") {
    return "";
  }
  return name.slice(position);
}

export function normalize(path: string): string {
  if (path === "") {
    return copyText(".");
  }
  return normalizePath(path);
}

function append(whole: string, part: string): string {
  if (whole === "") {
    return copyText(part);
  }
  if (whole.length === driveLength(whole)) {
    return `${whole}${part}`;
  }
  return `${whole}/${part}`;
}

export function join(...parts: string[]): string {
  let whole = "";
  for (const part of parts) {
    if (part === "") {
      continue;
    }
    const next = append(whole, part);
    free(whole);
    whole = next;
  }
  defer free(whole);
  return normalize(whole);
}

export function resolve(...parts: string[]): string {
  let whole = findCurrentDirectory();
  for (const part of parts) {
    if (part === "") {
      continue;
    }
    let base = whole;
    if (driveLength(part) > 0) {
      base = "";
    } else if (isAbsolute(part)) {
      base = whole.slice(0, driveLength(whole));
    }
    const next = append(base, part);
    free(whole);
    whole = next;
  }
  defer free(whole);
  const result = normalize(whole);
  if (result.length > rootLength(result) && result.endsWith("/")) {
    defer free(result);
    return copyText(result.slice(0, -1));
  }
  return result;
}

function lowerCode(code: number): number {
  if (code >= 65 && code <= 90) {
    return code + 32;
  }
  return code;
}

function isSameName(left: string, right: string): boolean {
  if (left === right || left.length !== right.length || !onWindows()) {
    return left === right;
  }
  for (let index = 0; index < left.length; index++) {
    if (lowerCode(left.charCodeAt(index)) !== lowerCode(right.charCodeAt(index))) {
      return false;
    }
  }
  return true;
}

export function relative(from: string, to: string): string {
  const start = resolve(from);
  defer free(start);
  const target = resolve(to);
  defer free(target);
  if (isSameName(start, target)) {
    return "";
  }
  if (!isSameName(start.slice(0, driveLength(start)), target.slice(0, driveLength(target)))) {
    return copyText(target);
  }
  const startParts = start.split("/");
  defer free(startParts);
  const targetParts = target.split("/");
  defer free(targetParts);
  let shared = 0;
  while (shared < startParts.length && shared < targetParts.length && isSameName(startParts[shared], targetParts[shared])) {
    shared++;
  }
  const parts: string[] = [];
  defer free(parts);
  for (let index = shared; index < startParts.length; index++) {
    if (startParts[index] !== "") {
      parts.push("..");
    }
  }
  for (let index = shared; index < targetParts.length; index++) {
    if (targetParts[index] !== "") {
      parts.push(targetParts[index]);
    }
  }
  return parts.join("/");
}
