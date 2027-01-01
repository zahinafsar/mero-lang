import { checkFailure } from "trust:system";

export { randomBytes } from "trust:random";

declare function bytesText(bytes: Slice<unumber8>): string;
declare function createHasher(name: number32): unumber64;
declare function decodeBase(text: string): unumber8[];
declare function decodeHex(text: string): unumber8[];
declare function decryptData(key: Slice<unumber8>, bytes: Slice<unumber8>): string;
declare function deriveKey(password: string, salt: Slice<unumber8>, cost: number, length: number32): unumber8[];
declare function encodeBase(bytes: Slice<unumber8>, forLinks: boolean): string;
declare function encodeHex(bytes: Slice<unumber8>): string;
declare function encryptData(key: Slice<unumber8>, text: string): unumber8[];
declare function equalBytes(left: Slice<unumber8>, right: Slice<unumber8>): boolean;
declare function finishHasher(hasher: unumber64): unumber8[];
declare function freeHasher(hasher: unumber64): void;
declare function hashData(name: number32, text: string): unumber8[];
declare function hashBytes(name: number32, bytes: Slice<unumber8>): unumber8[];
declare function randomBlock(count: number32): unumber8[];
declare function signData(name: number32, key: Slice<unumber8>, text: string): unumber8[];
declare function takeFailure(): number32;
declare function textBytes(text: string): unumber8[];
declare function updateHasher(hasher: unumber64, text: string): void;
declare function updateHasherBytes(hasher: unumber64, bytes: Slice<unumber8>): void;

export type HashName = "sha256" | "sha384" | "sha512" | "sha1" | "md5";

function codeOf(name: HashName): number32 {
  if (name === "sha256") {
    return 0;
  }
  if (name === "sha384") {
    return 1;
  }
  if (name === "sha512") {
    return 2;
  }
  if (name === "sha1") {
    return 3;
  }
  return 4;
}

export function hash(name: HashName, text: string): unumber8[] {
  return hashData(codeOf(name), text);
}

export function hashOfBytes(name: HashName, bytes: Slice<unumber8>): unumber8[] {
  return hashBytes(codeOf(name), bytes);
}

export function hmac(name: HashName, key: Slice<unumber8>, text: string): unumber8[] {
  return signData(codeOf(name), key, text);
}

export class Hasher {
  private handle: unumber64;

  constructor(name: HashName) {
    this.handle = createHasher(codeOf(name));
  }

  private requireOpen(): void {
    if (this.handle === 0) {
      throw new Error("this hash is already finished");
    }
  }

  update(text: string): void {
    this.requireOpen();
    updateHasher(this.handle, text);
  }

  updateBytes(bytes: Slice<unumber8>): void {
    this.requireOpen();
    updateHasherBytes(this.handle, bytes);
  }

  finish(): unumber8[] {
    this.requireOpen();
    const digest = finishHasher(this.handle);
    freeHasher(this.handle);
    this.handle = 0;
    return digest;
  }

  dispose(): void {
    if (this.handle !== 0) {
      freeHasher(this.handle);
    }
  }
}

export function scrypt(
  password: string,
  salt: Slice<unumber8>,
  length: number32 = 32,
  cost: number = 32768,
): unumber8[] {
  if (length < 1) {
    throw new Error("scrypt needs a length of at least 1");
  }
  const key = deriveKey(password, salt, cost, length);
  if (takeFailure() !== 0) {
    free(key);
    throw new Error("scrypt needs a cost that is a power of 2, from 2 to 1048576");
  }
  return key;
}

function checkKey(key: Slice<unumber8>): void {
  if (key.length !== 32) {
    throw new Error("a key must have 32 bytes");
  }
}

export function encrypt(key: Slice<unumber8>, text: string): unumber8[] {
  checkKey(key);
  return encryptData(key, text);
}

export function decrypt(key: Slice<unumber8>, bytes: Slice<unumber8>): string {
  checkKey(key);
  const text = decryptData(key, bytes);
  if (takeFailure() !== 0) {
    throw new Error("this data was changed or was encrypted with another key");
  }
  return text;
}

export { equalBytes };

export function toHex(bytes: Slice<unumber8>): string {
  return encodeHex(bytes);
}

export function fromHex(text: string): unumber8[] {
  const bytes = decodeHex(text);
  if (takeFailure() !== 0) {
    free(bytes);
    throw new Error("this text is not hexadecimal");
  }
  return bytes;
}

export function toBase64(bytes: Slice<unumber8>): string {
  return encodeBase(bytes, false);
}

export function toBase64Url(bytes: Slice<unumber8>): string {
  return encodeBase(bytes, true);
}

export function fromBase64(text: string): unumber8[] {
  const bytes = decodeBase(text);
  if (takeFailure() !== 0) {
    free(bytes);
    throw new Error("this text is not base64");
  }
  return bytes;
}

export function toBytes(text: string): unumber8[] {
  return textBytes(text);
}

export function toText(bytes: Slice<unumber8>): string {
  return bytesText(bytes);
}

export function randomUuid(): string {
  const bytes = randomBlock(16);
  defer free(bytes);
  bytes[6] = (bytes[6] & 15) | 64;
  bytes[8] = (bytes[8] & 63) | 128;
  const text = encodeHex(bytes);
  defer free(text);
  return `${text.slice(0, 8)}-${text.slice(8, 12)}-${text.slice(12, 16)}-${text.slice(16, 20)}-${text.slice(20)}`;
}
