import { Response, json, serve } from "mero:http";

using arena = createArena();
const previous = setAllocator(arena);
defer setAllocator(previous);

interface User { id: number; name: string; tags: string[] }

const server = serve({ port: 0 }, async (request) => {
  if (request.path === "/user") {
    return json(JSON.stringify({ id: 7, name: "Ann", tags: ["a", "é"] }));
  }
  if (request.path === "/echo") {
    const kind = request.header("content-type") ?? "none";
    const token = request.header("x-token") ?? "none";
    return new Response(`${request.method} ${kind} ${token} ${request.body}`, { status: 201, headers: { "X-Id": "9" } });
  }
  if (request.path === "/slow") {
    await new Promise<void>((resolve) => { setTimeout(resolve, 2000); });
  }
  return new Response("{broken", { status: 404 });
});

async function main(): Promise<void> {
  const base = `http://127.0.0.1:${server.port}`;
  const first = await fetch(`${base}/user`);
  const user = await first.json<User>();
  console.log(user, user.tags.length);
  console.log(await (await fetch(`${base}/user`)).text());
  const res = await fetch(`${base}/echo`, { method: "post", headers: { "Content-Type": "text/x", "X-Token": "t" }, body: "hi" });
  console.log(res.status, res.statusText, res.ok, res.headers.get("x-id"), res.headers.has("nope"), await res.text());
  const direct: User = await (await fetch(`${base}/user`)).json();
  console.log(direct.name);
  try {
    const broken: User = await (await fetch(`${base}/none`)).json();
    console.log(broken.id);
  } catch (error) {
    console.log("bad json", error.name);
  }
  const plain = await fetch(`${base}/echo`, { body: "x", method: "POST" });
  console.log(plain.body);
  const missing = await fetch(`${base}/none`);
  console.log(missing.ok, missing.status, missing.statusText);
  const control = new AbortController();
  setTimeout(() => control.abort(), 20);
  try {
    await fetch(`${base}/slow`, { signal: control.signal });
  } catch (error) {
    console.log(error.name, error.message, control.signal.aborted);
  }
  const headers = new Headers({ b: "2", "A-Key": "1" });
  headers.append("b", "3");
  for (const [name, value] of headers) {
    console.log(name, value);
  }
}

await main();
await server.close();
