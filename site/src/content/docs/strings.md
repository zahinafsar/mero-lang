---
title: Strings and printing
description: Text values, string methods and console.log.
---

Strings use single or double quotes:

```ts
const name = "mero";
let mood = 'good';
console.log(name === "mero");
```

The usual escapes work: `\n`, `\t`, `\\`, `\x41`, `\u0041` and `\u{1F600}`.

## Joining

Use `+` or a template string. Numbers and booleans are converted for you:

```ts
const count: number32 = 3;
using label = "count: " + count;
using line = `${label}, half: ${1.5}`;
console.log(line);
```

Joining makes a new string, which needs memory. `using` frees it when the block ends. The [memory page](../memory/) explains the rules.

## Length and indexing

`.length` and positions count the same way as in JavaScript: one for most characters, two for emoji and a few rare ones.

```ts
console.log("abc".length, "é".length, "😀".length);
console.log("héllo".slice(1, 3), "héllo"[1]);
```

```text
3 1 2
él é
```

In memory the text is UTF-8. A position inside an emoji gives the whole emoji, never half of one. That is the one difference from JavaScript.

To go through whole characters, use `for...of`:

```ts
for (const letter of "a😀") {
  console.log(letter);
}
```

## Methods

All string methods of JavaScript work. These look at the original text and need no memory:

| Method | Result |
|---|---|
| `slice`, `substring`, `substr`, `at`, `charAt` | Part of the text |
| `trim`, `trimStart`, `trimEnd` | The text without spaces at the ends |
| `indexOf`, `lastIndexOf`, `search` | A position, or -1 |
| `includes`, `startsWith`, `endsWith` | `true` or `false` |
| `charCodeAt`, `codePointAt` | The number of a character |
| `localeCompare` | The order of two texts, as a negative number, 0 or a positive number |

These make a new string or array, which you free:

| Method | Result |
|---|---|
| `toUpperCase`, `toLowerCase`, `normalize` | A changed copy |
| `padStart`, `padEnd`, `repeat`, `concat` | A longer copy |
| `replace`, `replaceAll` | A copy with the first match, or every match, replaced |
| `split` | An array of parts. Only the array is new |

```ts
using title = "  hello ".trim().toUpperCase().padStart(8, ".");
console.log(title);
```

```text
...HELLO
```

In a chain like this, Mero frees the texts in the middle. You free only the result.

`normalize` supports the forms NFC and NFD.

`replace`, `replaceAll` and `split` also take a [regular expression](../regular-expressions/), and so do `match`, `matchAll` and `search`.

`<` and `>` compare strings in alphabetical order by character code.

## Converting

```ts
const price = Number("4.50");
using text = String(price);
```

`parseInt("42px")`, `parseFloat`, `+"4.5"`, and number methods such as `toFixed(2)`, `toPrecision` and `toString(16)` work too.

`Number` gives `NaN` if the text is not a number. For a sized type, convert twice: `number32(Number("42"))`.

## console.log

`console.log` prints any number of values with a space between them:

```ts
let count: number32 = 3;
console.log("count:", count, true, 0.1 + 0.2);
```

```text
count: 3 true 0.30000000000000004
```

Arrays, objects, maps and class instances print the way they do in Node:

```ts
using user = { name: "Ann", age: 41 };
using scores = [90, 72];
console.log(user, scores);
```

```text
{ name: 'Ann', age: 41 } [ 90, 72 ]
```

Floats print with the fewest digits that identify them exactly. Very large and very small ones use an exponent, such as `1e+21`. `console.error` and `console.warn` print the same way to standard error.

The format codes `%s`, `%d`, `%i`, `%f`, `%o` and `%O` work in the first value. `console.table` prints rows and columns.
