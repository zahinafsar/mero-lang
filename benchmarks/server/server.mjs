import cluster from "node:cluster";
import { createServer } from "node:http";

const port = Number(process.argv[2]);
const threads = Number(process.argv[3]);

const start = () => {
  const server = createServer((request, response) => {
    if (request.url !== "/order") {
      response.writeHead(200, { "content-type": "text/plain; charset=utf-8" });
      response.end("Hello, World!");
      return;
    }
    const parts = [];
    request.on("data", (part) => {
      parts.push(part);
    });
    request.on("end", () => {
      const order = JSON.parse(Buffer.concat(parts).toString());
      let total = 0;
      for (const item of order.items) {
        total += item.price * item.count;
      }
      const body = JSON.stringify({ id: order.id, lines: order.items.length, total });
      response.writeHead(200, { "content-type": "application/json" });
      response.end(body);
    });
  });
  server.listen(port, "127.0.0.1");
};

if (threads > 1 && cluster.isPrimary) {
  for (let index = 0; index < threads; index++) {
    cluster.fork();
  }
} else {
  start();
}
