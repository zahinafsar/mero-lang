---
title: Networking
description: TCP, UDP, host names and secure connections.
---

For web servers and requests, see [HTTP](../http/). This page covers the layer below. Everything here is [async](../async/).

## TCP

```ts
import { connect, listen } from "trust:net";

using listener = listen({ port: 0 });

async function answer(): Promise<void> {
  using socket = await listener.accept();
  const line = await socket.readLine();
  if (line !== null) {
    await socket.write(`you said ${line}\n`);
    free(line);
  }
}

const answering = answer();
using socket = await connect("127.0.0.1", listener.port);
await socket.write("hello\n");
using reply = await socket.readAll();
console.log(reply.trim());
await answering;
```

```text
you said hello
```

Port 0 picks a free port. `listen` accepts connections from this computer only, unless you pass `host: "0.0.0.0"`.

| Socket method | What it does |
|---|---|
| `readLine()` | The next line without its line break, or `null` at the end |
| `readText()` | Whatever arrives next, or `""` at the end |
| `readAll()` | Everything until the other side is done |
| `read(buffer)` | Fills an `unumber8[]` and returns how many bytes came, 0 at the end |
| `write(text)`, `writeBytes(bytes)` | Sends it all |
| `end()` | Says that nothing more will be sent. Reading still works |
| `close()` | Closes the connection. `free` and `using` do it too |

`readLine` and `readAll` have no size limit, so do not use them on data from strangers without a limit of your own.

`socket.timeout = 5000` limits each wait to 5 seconds. `connect` takes a `timeout` option. A problem throws a `SystemError` with a `code`, such as `ECONNREFUSED` or `ETIMEDOUT`.

## Host names

```ts
import { lookup } from "trust:net";

const addresses = await lookup("127.0.0.1");
console.log(addresses[0]);
for (const address of addresses) {
  free(address);
}
free(addresses);
```

```text
127.0.0.1
```

`connect` looks names up by itself and tries each address in turn.

## UDP

```ts
import { openUdp } from "trust:net";

using here = openUdp();
using there = openUdp();
await here.send("ping", "127.0.0.1", there.port);
using message = await there.receive();
console.log(message.text, message.port === here.port);
```

```text
ping true
```

`message.bytes()` copies the content into an `unumber8[]`.

## Secure connections

`trust:tls` has the same sockets with TLS 1.2 or 1.3, from OpenSSL:

```ts
import { connectSecure } from "trust:tls";

async function main(): Promise<void> {
  using socket = await connectSecure("example.com", 443);
  await socket.write("GET / HTTP/1.1\r\nhost: example.com\r\nconnection: close\r\n\r\n");
  using line = await socket.readLine();
  console.log(line);
}
```

The certificate and the host name are always checked, against the certificates that come with macOS. For a private authority, pass its file as `authorities`.

`listenSecure({ port, certificate, key })` takes the paths of two PEM files and works like `listen`.

OpenSSL becomes part of your program, which then grows by about 3 MB. Programs that do not use it do not carry it.
