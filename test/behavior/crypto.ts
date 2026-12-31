import {
  Hasher,
  decrypt,
  encrypt,
  equalBytes,
  fromBase64,
  fromHex,
  hash,
  hmac,
  randomBytes,
  randomUuid,
  scrypt,
  toBase64,
  toBase64Url,
  toBytes,
  toHex,
  toText,
} from "trust:crypto";

function show(bytes: unumber8[]): void {
  const text = toHex(bytes);
  console.log(text);
  free(text);
  free(bytes);
}

show(hash("sha256", "abc"));
show(hash("sha384", "abc"));
show(hash("sha512", ""));
show(hash("sha1", "abc"));
show(hash("md5", "abc"));

const key = toBytes("key");
show(hmac("sha256", key, "The quick brown fox jumps over the lazy dog"));
free(key);

using hasher = new Hasher("sha256");
hasher.update("a");
const rest = toBytes("bc");
hasher.updateBytes(rest);
free(rest);
show(hasher.finish());

const salt = toBytes("NaCl");
show(scrypt("password", salt, 32, 1024));
free(salt);

for (const text of ["", "f", "fo", "foo", "foob", "??>>"]) {
  const bytes = toBytes(text);
  const plain = toBase64(bytes);
  const link = toBase64Url(bytes);
  const back = fromBase64(link);
  const same = toText(back);
  console.log(plain, link, same === text);
  free(bytes);
  free(plain);
  free(link);
  free(back);
  free(same);
}
show(fromHex("00fFa0"));

for (const wrong of ["a", "zz"]) {
  try {
    free(fromHex(wrong));
  } catch (error) {
    console.log(error.message);
  }
}
try {
  free(fromBase64("a*b="));
} catch (error) {
  console.log(error.message);
}

const secret = randomBytes(32);
const box = encrypt(secret, "attack at dawn");
const opened = decrypt(secret, box);
console.log(box.length, opened);
free(opened);
box[14] = box[14] ^ 1;
try {
  free(decrypt(secret, box));
} catch (error) {
  console.log(error.message);
}
console.log(equalBytes(secret, secret), equalBytes(secret, box));
free(box);
free(secret);

const id = randomUuid();
console.log(id.length, id[14], /^[0-9a-f-]+$/.test(id));
free(id);
