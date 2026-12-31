---
title: Regular expressions
description: Searching, taking apart and replacing text with patterns.
---

Write a pattern between slashes:

```ts
const text = "Ann: 41, Bob: 7";
console.log(/\d+/.test(text), text.search(/Bob/));
```

```text
true 9
```

The compiler checks the pattern, so a mistake in it is a compile error. A pattern written this way is created once and never needs freeing. One made with `new RegExp(source, flags)` does.

## Matches

`exec` and `match` return a `RegExpMatch`, or `null`:

```ts
const found = "Ann: 41".match(/(?<name>\w+): (\d+)/);
if (found) {
  console.log(found[0], found[2], found.group("name"), found.index);
  free(found);
}
```

```text
Ann: 41 41 Ann 0
```

`found[n]` panics if that group took no part in the match. `found.at(n)` and `found.group(name)` return `undefined` instead. The texts point into the original, so keep it until you are done.

With the `g` flag, `match` returns an array of all the matched texts, and `matchAll` goes through the matches one by one:

```ts
for (const pair of "a=1;b=2".matchAll(/(\w)=(\d)/g)) {
  console.log(pair[1], pair[2]);
}
```

```text
a 1
b 2
```

## Replacing and splitting

```ts
using swapped = "Smith, Ann".replace(/(\w+), (\w+)/, "$2 $1");
using louder = "one two".replace(/\w+/g, (word) => `<${word}>`);
using parts = "a1b22c".split(/\d+/);
console.log(swapped, louder, parts.join("|"));
```

```text
Ann Smith <one> <two> a|b|c
```

Without `g`, only the first match is replaced. In the replacement, `$1`, `$<name>`, `$&` and `$$` work as usual. A function gets the match and then up to nine groups. Memory it creates is freed when `replace` returns, so do not store it.

## What is supported

Groups, named groups, `\1` and `\k<name>`, lazy and greedy repeats, lookahead, lookbehind, and the flags `g`, `i`, `m`, `s`, `u` and `y`. `\p{...}` is not supported yet.

Patterns always work on whole characters, not bytes. `i` covers Latin, Greek, Cyrillic and Armenian letters.

Some patterns, such as `(a+)+b`, can take extremely long on text that almost matches. Do not run patterns from people you do not trust.
