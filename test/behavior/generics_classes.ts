interface Container<T> {
  size(): number;
  get(index: number): T;
}

class Stack<T> implements Container<T> {
  items: T[] = [];

  push(item: T): void {
    this.items.push(item);
  }

  pop(): T | undefined {
    if (this.items.length === 0) {
      return undefined;
    }
    return this.items.pop();
  }

  size(): number {
    return this.items.length;
  }

  get(index: number): T {
    return this.items[index];
  }

  convert<U>(change: (item: T) => U): Stack<U> {
    const result = new Stack<U>();
    for (const item of this.items) {
      result.push(change(item));
    }
    return result;
  }
}

class NamedStack<T> extends Stack<T> {
  constructor(public label: string) {
    super();
  }

  describe(): string {
    return this.label + " holds " + this.size();
  }
}

class Entry<K, V> {
  next: Entry<K, V> | null = null;

  constructor(public key: K, public value: V) {}
}

class Table<K, V> {
  head: Entry<K, V> | null = null;
  count = 0;

  set(key: K, value: V): void {
    const existing = this.find(key);
    if (existing !== null) {
      existing.value = value;
      return;
    }
    const entry = new Entry(key, value);
    entry.next = this.head;
    this.head = entry;
    this.count++;
  }

  find(key: K): Entry<K, V> | null {
    let current = this.head;
    while (current !== null) {
      if (current.key === key) {
        return current;
      }
      current = current.next;
    }
    return null;
  }

  get(key: K): V | undefined {
    return this.find(key)?.value;
  }
}

class Tree<T> {
  left: Tree<T> | null = null;
  right: Tree<T> | null = null;

  constructor(public value: T) {}

  insert(value: T, isBefore: (left: T, right: T) => boolean): void {
    if (isBefore(value, this.value)) {
      if (this.left === null) {
        this.left = new Tree(value);
      } else {
        this.left.insert(value, isBefore);
      }
    } else if (this.right === null) {
      this.right = new Tree<T>(value);
    } else {
      this.right.insert(value, isBefore);
    }
  }

  visit(use: (value: T) => void): void {
    this.left?.visit(use);
    use(this.value);
    this.right?.visit(use);
  }
}

function total(container: Container<number>): number {
  let sum = 0;
  for (let index = 0; index < container.size(); index++) {
    sum += container.get(index);
  }
  return sum;
}

using arena = createArena();
const previous = setAllocator(arena);

const numbers = new Stack<number>();
numbers.push(1);
numbers.push(2);
numbers.push(3);
console.log(total(numbers), numbers.pop(), numbers.size());
const texts = numbers.convert((value) => "#" + value);
console.log(texts.get(0) + texts.get(1), texts.size());
const empty: Stack<string> = new Stack();
console.log(empty.pop(), empty.pop() ?? "nothing");

const named = new NamedStack<boolean>("flags");
named.push(true);
console.log(named.describe(), named.get(0));

const ages = new Table<string, number>();
ages.set("ada", 36);
ages.set("bob", 40);
ages.set("ada", 37);
console.log(ages.get("ada"), ages.get("bob"), ages.get("eve"), ages.count);

const tree = new Tree(5);
for (const value of [8, 2, 9, 1, 7]) {
  tree.insert(value, (left, right) => left < right);
}
const seen: number[] = [];
tree.visit((value) => {
  seen.push(value);
});
console.log(seen.join(","));
setAllocator(previous);
