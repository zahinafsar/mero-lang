import { Reader, Writer, checkFailure, openReader, openWriter } from "trust:system";

export { LineIterator, Reader, SystemError, Writer } from "trust:system";

declare function takeFailure(): number32;
declare function copyText(text: string): string;
declare function readFileText(path: string): string;
declare function readFileBytes(path: string): unumber8[];
declare function writeFileText(path: string, text: string, mode: number32): void;
declare function writeFileBytes(path: string, bytes: Slice<unumber8>, mode: number32): void;
declare function loadDetails(path: string, followsLinks: boolean): boolean;
declare function detailKind(): number32;
declare function detailSize(): number;
declare function detailModified(): number;
declare function detailMode(): number32;
declare function createDirectory(path: string, withParents: boolean): void;
declare function listEntries(path: string): string;
declare function removePath(path: string, isDirectory: boolean): void;
declare function removeTree(path: string): void;
declare function renamePath(from: string, to: string): void;
declare function copyPath(from: string, to: string): void;
declare function createLink(target: string, path: string): void;
declare function readLinkText(path: string): string;
declare function findRealPath(path: string): string;
declare function findTemporaryDirectory(): string;
declare function createTemporaryDirectory(prefix: string): string;
declare function changeMode(path: string, mode: number32): void;

export type FileKind = "file" | "directory" | "link" | "other";

function kindOf(code: number32): FileKind {
  if (code === 102) {
    return "file";
  }
  if (code === 100) {
    return "directory";
  }
  if (code === 108) {
    return "link";
  }
  return "other";
}

export class FileInfo {
  readonly kind: FileKind;
  readonly size: number;
  readonly modified: number;
  readonly mode: number32;

  constructor(kind: FileKind, size: number, modified: number, mode: number32) {
    this.kind = kind;
    this.size = size;
    this.modified = modified;
    this.mode = mode;
  }

  get isFile(): boolean {
    return this.kind === "file";
  }

  get isDirectory(): boolean {
    return this.kind === "directory";
  }

  get isLink(): boolean {
    return this.kind === "link";
  }
}

export class DirectoryEntry {
  readonly name: string;
  readonly kind: FileKind;

  constructor(name: string, kind: FileKind) {
    this.name = name;
    this.kind = kind;
  }

  get isFile(): boolean {
    return this.kind === "file";
  }

  get isDirectory(): boolean {
    return this.kind === "directory";
  }

  get isLink(): boolean {
    return this.kind === "link";
  }
}

export class DirectoryListing {
  private text: string;
  readonly entries: DirectoryEntry[] = [];

  constructor(text: string) {
    this.text = copyText(text);
    if (text === "") {
      return;
    }
    const parts = this.text.split("\0");
    for (const part of parts) {
      this.entries.push(new DirectoryEntry(part.slice(1), kindOf(number32(part.charCodeAt(0)))));
    }
    free(parts);
  }

  get length(): number {
    return this.entries.length;
  }

  dispose(): void {
    for (const entry of this.entries) {
      free(entry);
    }
    free(this.entries);
    free(this.text);
  }
}

export function readFile(path: string): string {
  const text = readFileText(path);
  checkFailure("read", path);
  return text;
}

export function readBytes(path: string): unumber8[] {
  const bytes = readFileBytes(path);
  errdefer free(bytes);
  checkFailure("read", path);
  return bytes;
}

export function writeFile(path: string, text: string): void {
  writeFileText(path, text, 0);
  checkFailure("write", path);
}

export function appendFile(path: string, text: string): void {
  writeFileText(path, text, 1);
  checkFailure("write", path);
}

export function writeBytes(path: string, bytes: Slice<unumber8>): void {
  writeFileBytes(path, bytes, 0);
  checkFailure("write", path);
}

export function openRead(path: string): Reader {
  return openReader(path);
}

export function openWrite(path: string): Writer {
  return openWriter(path, false);
}

export function openAppend(path: string): Writer {
  return openWriter(path, true);
}

export function exists(path: string): boolean {
  const found = loadDetails(path, true);
  takeFailure();
  return found;
}

export function isFile(path: string): boolean {
  const found = loadDetails(path, true);
  takeFailure();
  return found && detailKind() === 102;
}

export function isDirectory(path: string): boolean {
  const found = loadDetails(path, true);
  takeFailure();
  return found && detailKind() === 100;
}

function currentDetails(): FileInfo {
  return new FileInfo(kindOf(detailKind()), detailSize(), detailModified(), detailMode());
}

export function stat(path: string): FileInfo {
  loadDetails(path, true);
  checkFailure("read the details of", path);
  return currentDetails();
}

export function statLink(path: string): FileInfo {
  loadDetails(path, false);
  checkFailure("read the details of", path);
  return currentDetails();
}

export function makeDirectory(path: string): void {
  createDirectory(path, false);
  checkFailure("create the directory", path);
}

export function makeDirectories(path: string): void {
  createDirectory(path, true);
  checkFailure("create the directory", path);
}

export function readDirectory(path: string): DirectoryListing {
  const text = listEntries(path);
  checkFailure("read the directory", path);
  defer free(text);
  return new DirectoryListing(text);
}

export function removeFile(path: string): void {
  removePath(path, false);
  checkFailure("remove", path);
}

export function removeDirectory(path: string): void {
  removePath(path, true);
  checkFailure("remove the directory", path);
}

export function removeAll(path: string): void {
  removeTree(path);
  checkFailure("remove", path);
}

export function rename(from: string, to: string): void {
  renamePath(from, to);
  checkFailure("rename", from);
}

export function copyFile(from: string, to: string): void {
  copyPath(from, to);
  checkFailure("copy", from);
}

export function makeLink(target: string, path: string): void {
  createLink(target, path);
  checkFailure("create the link", path);
}

export function readLink(path: string): string {
  const target = readLinkText(path);
  checkFailure("read the link", path);
  return target;
}

export function realPath(path: string): string {
  const found = findRealPath(path);
  checkFailure("resolve", path);
  return found;
}

export function setMode(path: string, mode: number32): void {
  changeMode(path, mode);
  checkFailure("change the mode of", path);
}

export function temporaryDirectory(): string {
  return findTemporaryDirectory();
}

export function makeTemporaryDirectory(prefix: string = "trust-"): string {
  const folder = findTemporaryDirectory();
  defer free(folder);
  const pattern = `${folder}/${prefix}`;
  defer free(pattern);
  const path = createTemporaryDirectory(pattern);
  checkFailure("create a directory in", folder);
  return path;
}
