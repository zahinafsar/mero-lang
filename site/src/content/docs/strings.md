---
title: Strings and printing
description: Text values, string methods and console.log.
---

Strings use single or double quotes:

```ts
const name = "trust";
let mood = 'good';
console.log(name === "trust");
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

Strings are UTF-8, and `.length` and positions count bytes. For English text that is one per character. Other characters take two to four:

```ts
console.log("abc".length, "é".length);
```

```text
3 2
```

`text[0]` is a string of one byte. To go through whole characters, use `for...of`:

```ts
for (const letter of "aé") {
  console.log(letter);
}
```

## Methods

| Method | Result | New memory |
|---|---|---|
| `slice(start, end)` | Part of the string. Negative positions count from the end | No |
| `trim()` | The string without spaces at the ends | No |
| `indexOf(search, from)` | Position of the first match, or -1 | No |
| `includes(search)`, `startsWith(search)`, `endsWith(search)` | `true` or `false` | No |
| `charCodeAt(index)` | The byte at a position, 0 to 255 | No |
| `split(separator)` | An array of parts | Only the array |
| `replace(search, value)`, `replaceAll(search, value)` | A copy with the first match, or every match, replaced | Yes |

`replace`, `replaceAll` and `split` also take a [regular expression](../regular-expressions/), and so do `match`, `matchAll` and `search`.

`<` and `>` compare strings in alphabetical order by character code.

## Converting

```ts
const price = Number("4.50");
using text = String(price);
```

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

Floats print with the fewest digits that identify them exactly. Very large and very small ones use an exponent, such as `1e+21`. `console.error` and `console.warn` print the same way to standard error.

Format codes such as `%d` are not supported: the compiler reports an error if the first of several values contains one.
