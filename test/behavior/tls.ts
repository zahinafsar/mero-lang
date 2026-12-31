import { makeTemporaryDirectory, removeAll } from "trust:fs";
import { join } from "trust:path";
import { run } from "trust:process";
import { Socket } from "trust:net";
import { connectSecure, listenSecure } from "trust:tls";

const folder = makeTemporaryDirectory("tls-");
const certificate = join(folder, "cert.pem");
const key = join(folder, "key.pem");
const configuration = [
  "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "2", "-subj", "/CN=localhost",
  "-addext", "subjectAltName=DNS:localhost", "-keyout", key, "-out", certificate,
];
free(run("/usr/bin/openssl", configuration, { stderr: "ignore" }));
free(configuration);

using listener = listenSecure({ port: 0, certificate: certificate, key: key });

async function answer(count: number): Promise<void> {
  for (let i = 0; i < count; i++) {
    using socket = await listener.accept();
    try {
      const line = await socket.readLine();
      if (line !== null) {
        await socket.write(`secure ${line}`);
        free(line);
      }
    } catch (error) {
      console.log(error.message);
    }
  }
}

const answering = answer(3);

async function ask(port: number, authorities: string, name: string): Promise<void> {
  try {
    using socket = await connectSecure("127.0.0.1", port, { authorities: authorities, name: name, timeout: 5000 });
    await socket.write("hello\n");
    const text = await socket.readAll();
    console.log(text);
    free(text);
  } catch (error) {
    console.log(error.message);
  }
}

await ask(listener.port, certificate, "localhost");
await ask(listener.port, certificate, "example.com");
await ask(listener.port, "", "localhost");
await answering;

try {
  free(listenSecure({ port: 0, certificate: key, key: key }));
} catch (error) {
  console.log(error.message.startsWith("cannot start a secure server: cannot use the certificate"));
}

removeAll(folder);
free(folder);
free(certificate);
free(key);
