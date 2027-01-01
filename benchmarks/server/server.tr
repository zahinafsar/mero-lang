import { Request, Response, json, serve } from "trust:http";
import { args } from "trust:process";

interface Item {
  name: string;
  price: number;
  count: number;
}

interface Order {
  id: number;
  items: Item[];
}

async function handle(request: Request): Promise<Response> {
  if (request.path === "/order") {
    const order = JSON.parse<Order>(request.body);
    let total = 0;
    for (const item of order.items) {
      total += item.price * item.count;
    }
    return json(JSON.stringify({ id: order.id, lines: order.items.length, total: total }));
  }
  return new Response("Hello, World!");
}

const server = serve({ port: Number(args[0]), threads: Number(args[1]) }, handle);
console.log(server.port);
