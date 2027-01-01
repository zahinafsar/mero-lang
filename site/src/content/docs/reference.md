---
title: Everything in Mero
description: Every keyword, operator, type, function and method, on one page.
---

Each name on this page works today. What is missing compared with JavaScript is listed on the [status page](../status/).

## Keywords

| Group | Words |
|---|---|
| Variables | `const`, `let`, `var`, `using` |
| Functions | `function`, `return`, `async`, `await`, `yield` |
| Conditions | `if`, `else`, `switch`, `case`, `default` |
| Loops | `for`, `of`, `in`, `while`, `do`, `break`, `continue` |
| Classes | `class`, `extends`, `implements`, `abstract`, `override`, `static`, `public`, `private`, `protected`, `readonly`, `get`, `set`, `new`, `this`, `super` |
| Types | `type`, `interface`, `enum`, `keyof`, `infer`, `typeof`, `as`, `satisfies` |
| Errors | `throw`, `try`, `catch`, `finally` |
| Memory | `defer`, `errdefer` |
| Modules | `import`, `export`, `from`, `declare`, `module` |
| Values | `true`, `false`, `null` |
| Operators | `instanceof`, `delete`, `void` |

`debugger` and `with` are reserved, but not supported. `#name` makes a private field.

## Operators

| Group | Operators |
|---|---|
| Arithmetic | `+`, `-`, `*`, `/`, `%`, `**`, `++`, `--` |
| Comparison | `===`, `!==`, `==`, `!=`, `<`, `>`, `<=`, `>=` |
| Logic | `&&`, `\|\|`, `!`, `??`, `? :` |
| Bits | `&`, `\|`, `^`, `~`, `<<`, `>>`, `>>>` |
| Assignment | `=`, and `+=`, `-=`, `*=`, `/=`, `%=`, `**=`, `&=`, `\|=`, `^=`, `<<=`, `>>=`, `>>>=`, `&&=`, `\|\|=`, `??=` |
| Access | `.`, `?.`, `[ ]`, `value!`, `...` |
| Words | `typeof`, `instanceof`, `in`, `delete`, `void` |

## Types

| Group | Types |
|---|---|
| Basic | `number`, `string`, `boolean`, `null`, `undefined`, `void`, `never` |
| Sized numbers | `number8`, `number16`, `number32`, `number64`, `unumber8`, `unumber16`, `unumber32`, `unumber64`, `float32` |
| Lists | `T[]`, `Array<T>`, `ReadonlyArray<T>`, `Slice<T>`, `FixedArray<T, N>`, tuples such as `[string, number]` |
| Objects and collections | `interface`, `{ ... }`, `Record<K, V>`, `Map<K, V>`, `Set<T>` |
| Async and iteration | `Promise<T>`, `Iterator<T>`, `Iterable<T>`, `IterableIterator<T>`, `IteratorResult<T>`, `Generator<T>` |
| Type helpers | `Partial`, `Required`, `Readonly`, `Pick`, `Omit`, `Exclude`, `Extract`, `NonNullable`, `ReturnType`, `Parameters` |
| Memory and C | `Allocator`, `Pointer<T>`, `CString`, `CLong`, `CUnsignedLong`, `CSize` |
| Combining | `A \| B`, `A & B`, `"a" \| "b"`, `T[K]`, `keyof T`, `typeof value`, conditional, mapped and template literal types |

Every sized number type is also a function that converts, such as `number32(value)`.

## Memory functions

Everything from here to [Modules](#modules) is built in and needs no import.

A class can have a `dispose` method. `free` and `using` call it first.

| Name | What it does |
|---|---|
| `free(value)` | Frees a string, array or object |
| `createArena()` | Makes an [arena](../memory/#arenas), which frees many values at once |
| `resetArena(arena)` | Empties an arena so it can be used again |
| `getAllocator()` | The allocator that new values use now |
| `setAllocator(allocator)` | Changes it, and gives back the one before |

## Global functions

| Name | What it does |
|---|---|
| `Number(value)`, `String(value)` | Convert to a number or a string |
| `parseInt(text, base)`, `parseFloat(text)` | Read a number from the start of a text |
| `isNaN(value)`, `isFinite(value)` | Check a number |
| `structuredClone(value)` | A deep copy |
| `setTimeout(work, ms)`, `clearTimeout(id)` | Run once later, or cancel it |
| `setInterval(work, ms)`, `clearInterval(id)` | Run again and again, or stop |
| `queueMicrotask(work)` | Run as soon as the current code pauses |
| `detach(promise)` | Let a promise run on its own |
| `fetch(address, options)` | Send an [HTTP request](../http/#requests-to-other-servers) |
| `encodeURIComponent(text)`, `decodeURIComponent(text)` | Encode or decode a part of an address |
| `encodeURI(text)`, `decodeURI(text)` | The same for a whole address |
| `btoa(text)`, `atob(text)` | To and from base64 |
| `performance.now()`, `performance.timeOrigin` | Milliseconds since the program started, and when that was |

Global values: `undefined`, `NaN`, `Infinity`.

## Console

| Name | What it does |
|---|---|
| `console.log`, `console.info`, `console.debug` | Print to standard output |
| `console.error`, `console.warn` | Print to standard error |
| `console.table` | Print rows and columns |

## Strings

| Name | What it does |
|---|---|
| `length` | Number of characters, counted as in JavaScript |
| `text[index]`, `at`, `charAt` | One character |
| `charCodeAt`, `codePointAt` | The number of a character |
| `slice`, `substring`, `substr` | A part of the text |
| `indexOf`, `lastIndexOf`, `search` | The position of a match, or -1 |
| `includes`, `startsWith`, `endsWith` | Whether the text contains something |
| `trim`, `trimStart`, `trimEnd` | Without spaces at the ends |
| `toUpperCase`, `toLowerCase`, `toLocaleUpperCase`, `toLocaleLowerCase` | A copy in upper or lower case |
| `padStart`, `padEnd`, `repeat`, `concat` | A longer copy |
| `replace`, `replaceAll` | A copy with matches replaced |
| `split` | An array of parts |
| `match`, `matchAll` | Matches of a regular expression |
| `localeCompare` | The order of two texts |
| `normalize`, `isWellFormed`, `toWellFormed` | Unicode forms and checks |
| `toString` | The text itself |
| `String.fromCharCode`, `String.fromCodePoint` | A text from character numbers |
| `String.raw` | A template without escapes |

## Numbers

| Name | What it does |
|---|---|
| `toFixed`, `toPrecision`, `toExponential` | Text with a chosen number of digits |
| `toString(base)` | Text, also in another base such as 16 |
| `Number.isInteger`, `Number.isSafeInteger`, `Number.isNaN`, `Number.isFinite` | Check a number |
| `Number.parseInt`, `Number.parseFloat` | The same as the global functions |
| `Number.EPSILON`, `Number.MAX_VALUE`, `Number.MIN_VALUE` | Limits of `number` |
| `Number.MAX_SAFE_INTEGER`, `Number.MIN_SAFE_INTEGER` | Limits of exact whole numbers |
| `Number.POSITIVE_INFINITY`, `Number.NEGATIVE_INFINITY`, `Number.NaN` | Special values |

A boolean has `toString`.

## Arrays

| Name | What it does |
|---|---|
| `length` | Number of values. Setting a smaller one shortens the array |
| `push`, `pop`, `shift`, `unshift` | Add or remove at the ends |
| `splice`, `fill`, `copyWithin`, `reverse`, `sort` | Change the array itself |
| `slice`, `concat`, `flat` | A new array |
| `map`, `filter`, `flatMap` | A new array made with a function |
| `toSorted`, `toReversed`, `toSpliced`, `with` | Changed copies |
| `find`, `findLast`, `at` | One value, or `undefined` |
| `findIndex`, `findLastIndex`, `indexOf`, `lastIndexOf` | A position, or -1 |
| `includes`, `some`, `every` | `true` or `false` |
| `reduce`, `reduceRight` | Combine all values |
| `forEach` | Run a function for every value |
| `join` | One text from all values |
| `keys`, `values`, `entries` | For `for...of` |
| `view` | Look at a part [without copying](../arrays/#views) |
| `Array.from`, `Array.of`, `Array.isArray` | Make or recognize an array |

## Objects

| Name | What it does |
|---|---|
| `Object.keys`, `Object.values`, `Object.entries` | The names, the values, or both |
| `Object.assign`, `Object.fromEntries` | Copy into an object, or make one from pairs |
| `Object.groupBy` | Sort values into groups |
| `Object.hasOwn`, `hasOwnProperty` | Whether a name exists |
| `Object.is` | Whether two values are the same |

## Map

| Name | What it does |
|---|---|
| `size` | Number of entries |
| `get`, `set`, `has`, `delete`, `clear` | Read and change entries |
| `forEach`, `keys`, `values`, `entries` | Go through them in order |
| `Map.groupBy` | Sort values into groups |

## Set

| Name | What it does |
|---|---|
| `size` | Number of values |
| `add`, `has`, `delete`, `clear` | Read and change values |
| `forEach`, `keys`, `values`, `entries` | Go through them in order |
| `union`, `intersection`, `difference` | A new set from two sets |
| `isSubsetOf`, `isSupersetOf`, `isDisjointFrom` | Compare two sets |

## Math

| Name | What it does |
|---|---|
| `Math.abs`, `Math.sign` | Size and sign |
| `Math.round`, `Math.floor`, `Math.ceil`, `Math.trunc`, `Math.fround` | Rounding |
| `Math.min`, `Math.max`, `Math.hypot` | Smallest, largest, and length |
| `Math.sqrt`, `Math.cbrt`, `Math.pow` | Roots and powers |
| `Math.exp`, `Math.expm1`, `Math.log`, `Math.log10`, `Math.log1p`, `Math.log2` | Exponents and logarithms |
| `Math.sin`, `Math.cos`, `Math.tan`, `Math.asin`, `Math.acos`, `Math.atan`, `Math.atan2` | Angles |
| `Math.sinh`, `Math.cosh`, `Math.tanh`, `Math.asinh`, `Math.acosh`, `Math.atanh` | Hyperbolic functions |
| `Math.clz32`, `Math.imul` | 32-bit integer helpers |
| `Math.random` | A random number from 0 up to 1 |
| `Math.PI`, `Math.E`, `Math.LN10`, `Math.LN2`, `Math.LOG10E`, `Math.LOG2E`, `Math.SQRT1_2`, `Math.SQRT2` | Constants |

## Dates

| Name | What it does |
|---|---|
| `Date.now`, `Date.parse`, `Date.UTC` | Milliseconds since 1970 |
| `getTime`, `setTime`, `valueOf` | The moment in milliseconds |
| `getFullYear`, `getMonth`, `getDate`, `getHours`, `getMinutes`, `getSeconds`, `getMilliseconds`, `getDay` | Read a part, in local time |
| `setFullYear`, `setMonth`, `setDate`, `setHours`, `setMinutes`, `setSeconds`, `setMilliseconds` | Change a part, in local time |
| `getUTCFullYear`, `getUTCMonth`, `getUTCDate`, `getUTCHours`, `getUTCMinutes`, `getUTCSeconds`, `getUTCMilliseconds`, `getUTCDay` | Read a part, in UTC |
| `setUTCFullYear`, `setUTCMonth`, `setUTCDate`, `setUTCHours`, `setUTCMinutes`, `setUTCSeconds`, `setUTCMilliseconds` | Change a part, in UTC |
| `getTimezoneOffset` | Minutes between UTC and local time |
| `toISOString`, `toJSON`, `toString`, `toDateString`, `toTimeString`, `toUTCString` | Write the date as text |

## Promises

| Name | What it does |
|---|---|
| `Promise.all` | Wait for all, or throw the first error |
| `Promise.allSettled` | Wait for all, and tell how each ended |
| `Promise.any` | The first that succeeds |
| `Promise.race` | The first that ends |
| `Promise.resolve`, `Promise.reject` | A finished promise |
| `Promise.withResolvers` | A promise with the functions that finish it |

## JSON

| Name | What it does |
|---|---|
| `JSON.parse`, `JSON.stringify` | Read and write JSON |
| `kind`, `isNull`, `length`, `names`, `items` | What a `JsonValue` holds |
| `get`, `has`, `at` | Look inside a `JsonValue` |
| `asString`, `asNumber`, `asBoolean`, `toString` | Take the value out of a `JsonValue` |

## Regular expressions

| Name | What it does |
|---|---|
| `test`, `exec`, `toString` | Use a pattern |
| `source`, `flags`, `global`, `ignoreCase`, `multiline`, `dotAll`, `sticky`, `lastIndex` | About a pattern |
| `match[n]`, `group(name)`, `index`, `input`, `length` | About a match |

## URLs and requests

| Name | What it has |
|---|---|
| `URL` | `href`, `origin`, `protocol`, `username`, `password`, `host`, `hostname`, `port`, `pathname`, `search`, `searchParams`, `hash`, `toString`, `toJSON`, `URL.canParse`, `URL.parse` |
| `URLSearchParams` | `size`, `get`, `getAll`, `set`, `append`, `delete`, `has`, `sort`, `forEach`, `keys`, `values`, `entries`, `toString` |
| `Headers` | `get`, `set`, `append`, `has`, `delete`, `getSetCookie`, `forEach`, `keys`, `values`, `entries` |
| `FetchResponse` | `status`, `statusText`, `ok`, `url`, `redirected`, `headers`, `body`, `json`, `text`, `header`, `headerCount`, `headerName`, `headerValue` |
| `FetchOptions` | `method`, `headers`, `body`, `signal`, `timeout`, `redirects`, `bodyLimit`, `authorities` |
| `AbortController` | `signal`, `abort` |
| `AbortSignal` | `aborted`, `throwIfAborted` |
| `TextEncoder` | `encoding`, `encode` |
| `TextDecoder` | `encoding`, `fatal`, `ignoreBOM`, `decode` |

## Errors

`Error`, `TypeError`, `RangeError`, `SyntaxError`, `ReferenceError`, `URIError`, `EvalError`, `AggregateError` and `JsonError` have `name` and `message`. An `AggregateError` also has `errors`.

## Generators

| Name | What it does |
|---|---|
| `next`, `return` | Get the next value, or stop early |

## C pointers

| Name | What it does |
|---|---|
| `new Pointer<T>(count)` | Memory for C code |
| `value`, `address`, `pointer[index]` | Read and change what it points to |
| `offset`, `cast`, `text`, `view` | Move it, change its type, or read from it |
| `CString(text)` | A copy of a text for C |

## Modules

Import these by name, as in `import { readFile } from "mero:fs"`.

### mero:io

More on the [files](../files/) page.

| Name | What it does |
|---|---|
| `stdin`, `stdout`, `stderr` | The streams of the program |
| `Reader` | `isOpen`, `isTerminal`, `readLine`, `lines`, `readAll`, `read`, `seek`, `close` |
| `Writer` | `isOpen`, `isTerminal`, `columns`, `write`, `writeLine`, `writeBytes`, `flush`, `close` |
| `LineIterator` | `next`. What `lines()` gives |
| `SystemError` | An error from the system, with `code` |

### mero:fs

More on the [files](../files/) page.

| Name | What it does |
|---|---|
| `readFile`, `readBytes` | Read a whole file |
| `writeFile`, `writeBytes`, `appendFile` | Write a whole file, or add to it |
| `openRead`, `openWrite`, `openAppend` | Open a file as a `Reader` or `Writer` |
| `exists`, `isFile`, `isDirectory` | Check a path |
| `stat`, `statLink` | Details of a file or link |
| `makeDirectory`, `makeDirectories`, `readDirectory` | Make and list folders |
| `removeFile`, `removeDirectory`, `removeAll` | Delete |
| `rename`, `copyFile` | Move and copy |
| `makeLink`, `readLink`, `realPath` | Links |
| `setMode` | Change permissions |
| `temporaryDirectory`, `makeTemporaryDirectory` | Places for temporary files |
| `FileInfo` | `kind`, `size`, `modified`, `mode`, `isFile`, `isDirectory`, `isLink` |
| `DirectoryListing` | `entries`, `length` |
| `DirectoryEntry` | `name`, `kind`, `isFile`, `isDirectory`, `isLink` |

`mero:fs` also exports `Reader`, `Writer`, `LineIterator` and `SystemError`, and the type `FileKind`.

### mero:path

More on the [files](../files/) page.

| Name | What it does |
|---|---|
| `join`, `resolve`, `normalize`, `relative` | Build paths |
| `basename`, `dirname`, `extname` | Take a path apart |
| `isAbsolute` | Whether a path starts at the root |
| `separator` | The sign between folders |

### mero:process

More on the [processes](../processes/) page.

| Name | What it does |
|---|---|
| `args` | The arguments of the program |
| `getEnv`, `setEnv`, `removeEnv`, `envNames` | Environment variables |
| `exit`, `processId`, `executablePath` | This program |
| `currentDirectory`, `changeDirectory` | The current folder |
| `run`, `spawn` | Start another program, and wait for it or not |
| `kill`, `watchSignal`, `ignoreSignal`, `resetSignal`, `receivedSignal`, `waitForSignal` | Signals |
| `RunResult` | `code`, `signal`, `stdout`, `stderr`, `isSuccess` |
| `ChildProcess` | `id`, `stdin`, `stdout`, `stderr`, `signal`, `wait`, `kill` |

It also exports `Reader`, `Writer`, `LineIterator` and `SystemError`, and the types `Signal`, `StreamMode`, `RunOptions` and `SpawnOptions`.

### mero:time

More on the [math and dates](../math-and-time/) page.

| Name | What it does |
|---|---|
| `now` | Milliseconds for measuring |
| `sleep` | Stop the thread for a while |
| `delay` | A promise that finishes later |

### mero:random

More on the [math and dates](../math-and-time/) page.

| Name | What it does |
|---|---|
| `random`, `randomInteger`, `randomBytes` | Random values from the system |
| `Random` | The same sequence for the same seed: `next`, `integer` |

### mero:thread

More on the [threads](../threads/) page.

| Name | What it does |
|---|---|
| `spawn` | Run a function on a new thread |
| `cpuCount` | Number of processors |
| `Thread` | `join`, `finished` |
| `Mutex` | `lock`, `tryLock`, `unlock` |
| `Atomic` | `load`, `store`, `add`, `subtract`, `exchange`, `compareExchange` |
| `Channel` | `length`, `send`, `receive`, `tryReceive`, `close` |

### mero:net

More on the [networking](../networking/) page.

| Name | What it does |
|---|---|
| `connect`, `listen` | Open a TCP connection, or wait for them |
| `lookup` | Find the addresses of a host |
| `openUdp` | Open a UDP socket |
| `Socket` | `timeout`, `isOpen`, `remoteAddress`, `remotePort`, `read`, `readText`, `readLine`, `readAll`, `write`, `writeBytes`, `end`, `close` |
| `Listener` | `port`, `isOpen`, `accept`, `close` |
| `UdpSocket` | `port`, `timeout`, `send`, `receive`, `close` |
| `Datagram` | `text`, `address`, `port`, `bytes` |

It also exports `SystemError`, and the types `ConnectOptions`, `ListenOptions` and `UdpOptions`.

### mero:tls

More on the [networking](../networking/) page.

| Name | What it does |
|---|---|
| `connectSecure`, `listenSecure` | The same as in `mero:net`, encrypted |
| `SecureListener` | `port`, `accept`, `close` |

It also exports `Socket` and `SystemError`, and the types `SecureConnectOptions` and `SecureListenOptions`.

### mero:http

More on the [HTTP](../http/) page.

| Name | What it does |
|---|---|
| `serve`, `serveSecure` | Start a server |
| `json`, `html` | Make a response with that content type |
| `Request` | `method`, `url`, `path`, `query`, `body`, `header`, `headerCount`, `headerName`, `headerValue`, `parameter`, `remoteAddress` |
| `Response` | `status`, `body`, `contentType`, `setHeader` |
| `Server` | `port`, `close` |

It also exports `SystemError`, and the types `HeaderList`, `ResponseOptions`, `ServeOptions` and `SecureServeOptions`.

### mero:crypto

More on the [cryptography](../cryptography/) page.

| Name | What it does |
|---|---|
| `hash`, `hashOfBytes`, `hmac`, `scrypt` | Hashes and passwords |
| `encrypt`, `decrypt` | Protect data with a key |
| `equalBytes` | Compare secrets safely |
| `toHex`, `fromHex`, `toBase64`, `toBase64Url`, `fromBase64` | Bytes as text |
| `toBytes`, `toText` | Text to bytes and back |
| `randomBytes`, `randomUuid` | Random keys and names |
| `Hasher` | `update`, `updateBytes`, `finish` |

It also exports the type `HashName`.

### mero:test

More on the [testing](../testing/) page.

| Name | What it does |
|---|---|
| `test` | Describe one test |
| `expect` | Check a value: `toBe`, `toEqual`, `toThrow`, and `not` before any of them |

`expect` gives an `Expectation`, or a `CallExpectation` for a function.
