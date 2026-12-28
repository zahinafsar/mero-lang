import type { Visitor } from "./visitor.ts";

export default class Node<T> {
  next: Node<T> | null = null;

  constructor(private readonly value: T) {}

  accept(visitor: Visitor<T>): void {
    visitor.visit(this.value);
    this.next?.accept(visitor);
  }
}

export abstract class Base {
  abstract label(): string;

  shown(): string {
    return "<" + this.label() + ">";
  }
}
