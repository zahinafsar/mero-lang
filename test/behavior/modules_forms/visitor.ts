import Node, { Base } from "./default_class.ts";

export interface Visitor<T> {
  visit(value: T): void;
}

export class Collector<T> extends Base implements Visitor<T> {
  seen: T[] = [];

  visit(value: T): void {
    this.seen.push(value);
  }

  label(): string {
    return "collector " + this.seen.length;
  }

}

export function chain<T>(values: T[]): Node<T> | null {
  let head: Node<T> | null = null;
  for (let index = values.length - 1; index >= 0; index--) {
    const node = new Node(values[index]);
    node.next = head;
    head = node;
  }
  return head;
}
