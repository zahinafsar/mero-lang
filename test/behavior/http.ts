import { Request, Response, fetch, html, json, serve } from "trust:http";
import { connect } from "trust:net";
import { Mutex } from "trust:thread";

interface User {
  name: string;
  age: number;
}

const lock = new Mutex();
let visits = 0;

async function handle(request: Request): Promise<Response> {
  const path = request.path;
  if (path === "/user") {
    const user = JSON.parse<User>(request.body);
    return json(JSON.stringify({ name: user.name, older: user.age + 1 }), 201);
  }
  if (path === "/search") {
    return new Response(`${request.parameter("q") ?? "nothing"}|${request.parameter("missing") ?? "none"}`);
  }
  if (path === "/slow") {
    await new Promise<void>((resolve) => {
      setTimeout(resolve, 5);
    });
    return new Response("slow");
  }
  if (path === "/page") {
    const page = html("<p>hi</p>");
    page.setHeader("x-one", "1");
    return page;
  }
  if (path === "/old") {
    return new Response("", { status: 302, headers: [["location", "/new?from=old"]] });
  }
  if (path === "/new") {
    return new Response(`${request.method} ${request.query} [${request.body}]`);
  }
  if (path === "/loop") {
    return new Response("", { status: 302, headers: [["location", "/loop"]] });
  }
  if (path === "/broken") {
    throw new Error("handler broke");
  }
  if (path === "/bad-header") {
    return new Response("x", { headers: [["x-a", "1\r\nx-b: 2"]] });
  }
  if (path === "/empty") {
    return new Response("ignored", { status: 204 });
  }
  if (path === "/visit") {
    lock.lock();
    defer lock.unlock();
    visits++;
    return new Response("ok");
  }
  if (path === "/header") {
    return new Response(request.header("X-Custom") ?? "none");
  }
  return new Response(`${request.method} ${request.url} ${request.body}`);
}

const server = serve({ port: 0, bodyLimit: 1000 }, handle);
const base = `http://127.0.0.1:${server.port}`;

async function show(path: string, method: string, body: string): Promise<void> {
  const url = `${base}${path}`;
  defer free(url);
  try {
    const reply = await fetch(url, { method: method, body: body, headers: [["x-custom", "yes"]], redirects: 3 });
    console.log(path, reply.status, reply.header("content-type") ?? "none", reply.body);
    free(reply);
  } catch (error) {
    console.log(path, error.message.length > 0);
  }
}

await show("/user", "POST", "{\"name\": \"Ada\", \"age\": 36}");
await show("/search?q=a%20b+c&x=1", "GET", "");
await show("/slow", "GET", "");
await show("/page", "GET", "");
await show("/old", "POST", "gone");
await show("/loop", "GET", "");
await show("/empty", "GET", "");
await show("/header", "GET", "");
await show("/page", "HEAD", "");
await show("/any?x", "PUT", "body");

async function raw(name: string, text: string): Promise<void> {
  using socket = await connect("127.0.0.1", server.port);
  socket.timeout = 5000;
  await socket.write(text);
  socket.end();
  const answer = await socket.readAll();
  defer free(answer);
  const lines = answer.split("\r\n");
  defer free(lines);
  let shown = "";
  for (const line of lines) {
    if (line.startsWith("HTTP/1.1") || line.startsWith("connection")) {
      const previous = shown;
      shown = `${previous}${line};`;
      free(previous);
    }
  }
  console.log(name, shown, lines[lines.length - 1]);
  free(shown);
}

await raw("pipelined", "GET /1 HTTP/1.1\r\nhost: a\r\n\r\nGET /2 HTTP/1.1\r\nhost: a\r\n\r\n");
await raw("chunked", "POST /c HTTP/1.1\r\nhost: a\r\ntransfer-encoding: chunked\r\n\r\n3\r\nabc\r\nA;x=1\r\n0123456789\r\n0\r\nt: 1\r\n\r\n");
await raw("old", "GET /o HTTP/1.0\r\n\r\n");
await raw("absolute", "GET http://a/page?x HTTP/1.1\r\nhost: a\r\nconnection: close\r\n\r\n");
await raw("no host", "GET / HTTP/1.1\r\n\r\n");
await raw("two hosts", "GET / HTTP/1.1\r\nhost: a\r\nhost: b\r\n\r\n");
await raw("both lengths", "POST / HTTP/1.1\r\nhost: a\r\ncontent-length: 3\r\ntransfer-encoding: chunked\r\n\r\n0\r\n\r\n");
await raw("two lengths", "POST / HTTP/1.1\r\nhost: a\r\ncontent-length: 3\r\ncontent-length: 4\r\n\r\nabcd");
await raw("negative length", "POST / HTTP/1.1\r\nhost: a\r\ncontent-length: -1\r\n\r\n");
await raw("space in name", "GET / HTTP/1.1\r\nhost : a\r\n\r\n");
await raw("folded", "GET / HTTP/1.1\r\nhost: a\r\n b: c\r\n\r\n");
await raw("bare newline", "GET / HTTP/1.1\nhost: a\n\n");
await raw("bad chunk", "POST / HTTP/1.1\r\nhost: a\r\ntransfer-encoding: chunked\r\n\r\nzz\r\n");
await raw("short chunk", "POST / HTTP/1.1\r\nhost: a\r\ntransfer-encoding: chunked\r\n\r\n2\r\nabc\r\n0\r\n\r\n");
await raw("other coding", "POST / HTTP/1.1\r\nhost: a\r\ntransfer-encoding: gzip, chunked\r\n\r\n");
await raw("too large", "POST / HTTP/1.1\r\nhost: a\r\ncontent-length: 1001\r\n\r\n");
await raw("version", "GET / HTTP/2.0\r\nhost: a\r\n\r\n");
await raw("noise", "hello\r\n\r\n");
await raw("nothing", "");

async function visit(count: number, port: number): Promise<void> {
  const url = `http://127.0.0.1:${port}/visit`;
  defer free(url);
  for (let i = 0; i < count; i++) {
    free(await fetch(url));
  }
}

const parallel = serve({ port: 0, threads: 3 }, handle);
const visitors: Promise<void>[] = [];
for (let i = 0; i < 6; i++) {
  visitors.push(visit(30, parallel.port));
}
for (const visitor of visitors) {
  await visitor;
}
free(visitors);
await parallel.close();
free(parallel);
console.log(visits);

await server.close();
free(server);
free(lock);
for (const wrong of ["ftp://a/", "http://", "http://a b/", "http://user@host/", "http://a:99999/"]) {
  try {
    free(await fetch(wrong));
  } catch (error) {
    console.log(error.message);
  }
}
free(base);
