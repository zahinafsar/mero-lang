declare function copyText(text: string): string;
declare function normalizePath(path: string): string;
declare function findCurrentDirectory(): string;

export const separator = "/";

function trimmedEnd(path: string): number {
  let end = path.length;
  while (end > 1 && path.charCodeAt(end - 1) === 47) {
    end--;
  }
  return end;
}

function lastSeparator(path: string, end: number): number {
  let position = end - 1;
  while (position >= 0 && path.charCodeAt(position) !== 47) {
    position--;
  }
  return position;
}

export function isAbsolute(path: string): boolean {
  return path.startsWith("/");
}

export function basename(path: string, suffix: string = ""): string {
  const end = trimmedEnd(path);
  const name = path.slice(lastSeparator(path, end) + 1, end);
  if (suffix !== "" && name !== suffix && name.endsWith(suffix)) {
    return name.slice(0, name.length - suffix.length);
  }
  return name;
}

export function dirname(path: string): string {
  const position = lastSeparator(path, trimmedEnd(path));
  if (position < 0) {
    return ".";
  }
  if (position === 0) {
    return "/";
  }
  return path.slice(0, trimmedEnd(path.slice(0, position)));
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
    if (isAbsolute(part)) {
      base = "";
    }
    const next = append(base, part);
    free(whole);
    whole = next;
  }
  defer free(whole);
  const result = normalize(whole);
  if (result.length > 1 && result.endsWith("/")) {
    defer free(result);
    return copyText(result.slice(0, -1));
  }
  return result;
}

export function relative(from: string, to: string): string {
  const start = resolve(from);
  defer free(start);
  const target = resolve(to);
  defer free(target);
  if (start === target) {
    return "";
  }
  const startParts = start.split("/");
  defer free(startParts);
  const targetParts = target.split("/");
  defer free(targetParts);
  let shared = 0;
  while (shared < startParts.length && shared < targetParts.length && startParts[shared] === targetParts[shared]) {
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
