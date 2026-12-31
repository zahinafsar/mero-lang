---
title: HTTP
description: Web servers and requests.
---

## A server

```ts
import { Response, json, serve } from "trust:http";

serve({ port: 8080 }, async (request) => {
  if (request.path === "/hello") {
    const name = request.parameter("name") ?? "world";
    return new Response(`Hello, ${name}!`);
  }
  if (request.path === "/status") {
    return json(JSON.stringify({ ok: true }));
  }
  return new Response("Not found", { status: 404 });
});
```

The program runs until you stop it. The server listens on this computer only, unless you pass `host: "0.0.0.0"`.

### Nothing to free in a handler

Each request gets its own [arena](../memory/#arenas). Strings, arrays and objects made while handling it are freed together once the response is sent, so a handler does not free anything.

The other side of this: anything that must outlive the request has to come from another allocator. The data in `request` does not outlive it either.

```ts
import { Response, fetch, serve } from "trust:http";

const main = getAllocator();
const names: string[] = [];

const server = serve({ port: 0 }, async (request) => {
  const previous = setAllocator(main);
  names.push(`visited ${request.path}`);
  setAllocator(previous);
  return new Response("ok");
});

free(await fetch(`http://127.0.0.1:${server.port}/home`));
console.log(names[0]);
await server.close();
free(server);
free(names[0]);
free(names);
```

```text
visited /home
```

### Requests

| Property | Content |
|---|---|
| `method`, `path`, `query` | `"GET"`, `"/hello"`, `"name=Ann"` |
| `url` | The path and query as they were sent |
| `parameter(name)` | One decoded value from the query, or `undefined` |
| `header(name)` | A header, or `undefined`. Upper and lower case are the same |
| `body` | The whole body as text. Use `JSON.parse<T>(request.body)` for JSON |
| `remoteAddress()` | Where the request came from |

### Responses

`new Response(body, { status, headers })` is plain text. `json(text, status)` and `html(text, status)` set the content type. Headers are pairs, `[["cache-control", "no-store"]]`, or added with `response.setHeader(name, value)`. A header with a line break is refused.

If a handler throws, the client gets status 500 and the message goes to standard error.

### Options

| Option | Meaning | Default |
|---|---|---|
| `port` | 0 picks a free one, see `server.port` | |
| `host` | Address to listen on | `"127.0.0.1"` |
| `threads` | How many threads answer requests | 1 |
| `timeout` | Longest wait for a client, in milliseconds | 60000 |
| `bodyLimit` | Largest body in bytes | 16 MB |

With more than one thread, handlers run at the same time. Shared data then needs a [lock](../threads/#sharing-memory), and debug builds stop at a data race.

`await server.close()` stops accepting, finishes the requests in progress and closes idle connections. Free the server after that.

### HTTPS

`serveSecure` takes the same options plus the paths of a certificate and its key:

```ts
import { Response, serveSecure } from "trust:http";

function start(): void {
  serveSecure({ port: 8443, certificate: "cert.pem", key: "key.pem" }, async (request) => {
    return new Response("secret");
  });
}
```

## Requests to other servers

```ts
import { Response, fetch, serve } from "trust:http";

const server = serve({ port: 0 }, async (request) => new Response(`${request.method} ${request.body}`));

using reply = await fetch(`http://127.0.0.1:${server.port}/`, {
  method: "POST",
  headers: [["content-type", "text/plain"]],
  body: "hi",
  timeout: 5000,
});
console.log(reply.status, reply.ok, reply.body);
await server.close();
free(server);
```

```text
200 true POST hi
```

`fetch` reads the whole response. It returns normally for statuses such as 404, so check `ok` or `status`. It throws if there is no valid response.

- It follows up to 10 redirects. `redirects: 0` turns that off. `authorization` and `cookie` headers are not sent on to another site.
- `https` addresses always have their certificate checked.
- Connections are kept and used again.
- `bodyLimit` is 256 MB unless you change it.

## Not supported yet

- HTTP/2 and WebSockets
- Sending or receiving a body in pieces
- Compression, cookies helpers and proxies
