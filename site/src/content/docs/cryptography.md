---
title: Cryptography
description: Hashes, signatures, passwords, encryption and encodings.
---

`trust:crypto` uses OpenSSL, which becomes part of programs that import it.

## Hashes

```ts
import { hash, toHex } from "trust:crypto";

using digest = hash("sha256", "abc");
using text = toHex(digest);
console.log(text);
```

```text
ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad
```

The names are `sha256`, `sha384`, `sha512`, `sha1` and `md5`. The last two are broken and only there for old formats. `hashOfBytes` takes bytes. For data that comes in pieces, use a `Hasher` with `update`, `updateBytes` and `finish`.

## Signing

`hmac(name, key, text)` signs a message with a secret key. Compare the result with `equalBytes`, which always takes the same time:

```ts
import { equalBytes, hmac, toBytes } from "trust:crypto";

using key = toBytes("secret");
using signature = hmac("sha256", key, "message");
using again = hmac("sha256", key, "message");
console.log(equalBytes(signature, again));
```

```text
true
```

## Passwords

Never store a password or a plain hash of it. Store the salt and the result of `scrypt`, which is slow on purpose:

```ts
import { equalBytes, randomBytes, scrypt } from "trust:crypto";

using salt = randomBytes(16);
using stored = scrypt("hunter2", salt);
using attempt = scrypt("hunter3", salt);
console.log(equalBytes(stored, attempt));
```

```text
false
```

## Encryption

`encrypt` uses AES-256-GCM with a new random nonce each time. `decrypt` throws if the data was changed or the key is wrong:

```ts
import { decrypt, encrypt, randomBytes } from "trust:crypto";

using key = randomBytes(32);
using box = encrypt(key, "attack at dawn");
using text = decrypt(key, box);
console.log(text);
```

```text
attack at dawn
```

The key must be 32 random bytes, not a password. Use `scrypt` to get one from a password.

## Encodings

`toHex`, `fromHex`, `toBase64`, `toBase64Url`, `fromBase64`, `toBytes` and `toText` convert between bytes and text. `randomUuid()` makes an identifier.
