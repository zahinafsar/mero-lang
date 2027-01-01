---
title: URLs and encoding
description: Take addresses apart, build queries, and encode text.
---

Everything on this page is built in and needs no import.

## URL

```ts
using url = new URL("/search?q=tea#top", "https://example.com:8080/home");
console.log(url.host, url.pathname, url.hash);
url.searchParams.set("page", "2");
console.log(url.href);
```

```text
example.com:8080 /search #top
https://example.com:8080/search?q=tea&page=2#top
```

An address that makes no sense throws a `TypeError`. `URL.canParse(text)` checks first. The rules are those of browsers.

## URLSearchParams

```ts
using query = new URLSearchParams({ name: "Ann Lee", tag: "a&b" });
query.append("tag", "c");
console.log(query.get("name"), query.getAll("tag"));
using text = query.toString();
console.log(text);
```

```text
Ann Lee [ 'a&b', 'c' ]
name=Ann+Lee&tag=a%26b&tag=c
```

## Encoding

```ts
using part = encodeURIComponent("a b&c");
using back = decodeURIComponent(part);
using packed = btoa("hello");
using plain = atob(packed);
console.log(part, back, packed, plain);
```

```text
a%20b%26c a b&c aGVsbG8= hello
```

`TextEncoder` and `TextDecoder` change text to bytes, a `unumber8[]`, and back.
