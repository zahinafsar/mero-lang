import { Socket, connect, listen, lookup, openUdp } from "trust:net";

async function echo(socket: Socket): Promise<void> {
  using connection = socket;
  while (true) {
    const line = await connection.readLine();
    if (line === null) {
      return;
    }
    await connection.write(`echo ${line}\n`);
    free(line);
  }
}

using listener = listen({ port: 0 });

async function acceptAll(count: number): Promise<void> {
  for (let i = 0; i < count; i++) {
    detach(echo(await listener.accept()));
  }
}

const accepting = acceptAll(3);

async function talk(name: string): Promise<string> {
  using socket = await connect("127.0.0.1", listener.port, { timeout: 5000 });
  await socket.write(`hello ${name}\nagain\r\n`);
  const first = await socket.readLine();
  defer free(first!);
  const second = await socket.readLine();
  defer free(second!);
  socket.end();
  const rest = await socket.readAll();
  defer free(rest);
  return `${first} | ${second} | ${rest.length}`;
}

const answers = await Promise.all([talk("a"), talk("b"), talk("c")]);
for (const answer of answers) {
  console.log(answer);
  free(answer);
}
await accepting;

const pieces: string[] = [];
for (let i = 0; i < 3000000; i++) {
  pieces.push("x");
}
const big = pieces.join("");
free(pieces);
async function sendBig(): Promise<void> {
  using socket = await listener.accept();
  await socket.write(big);
}
const sending = sendBig();
using reader = await connect("localhost", listener.port);
let received = 0;
const buffer = new Array<unumber8>(65536);
while (true) {
  const count = await reader.read(buffer);
  if (count === 0) {
    break;
  }
  received += count;
}
await sending;
free(buffer);
free(big);
console.log(received);

try {
  using silent = await connect("127.0.0.1", listener.port);
  silent.timeout = 20;
  free(await silent.readText());
} catch (error) {
  console.log(error.message);
}

const closed = listen({ port: 0 });
const unused = closed.port;
free(closed);
try {
  free(await connect("127.0.0.1", unused));
} catch (error) {
  console.log(error.name, error.message);
}
try {
  free(await connect("nothing.invalid", 80));
} catch (error) {
  console.log(error.message);
}

const addresses = await lookup("127.0.0.1");
console.log(addresses.length, addresses[0]);
for (const address of addresses) {
  free(address);
}
free(addresses);

using one = openUdp();
using two = openUdp();
await one.send("ping", "127.0.0.1", two.port);
const message = await two.receive();
console.log(message.text, message.address, message.port === one.port);
await two.send("pong", message.address, message.port);
free(message);
const reply = await one.receive();
const bytes = reply.bytes();
console.log(reply.text, bytes.length);
free(bytes);
free(reply);
