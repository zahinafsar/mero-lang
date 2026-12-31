function greet(name: string) {
  using message = "Hello, " + name;
  console.log(message);
}

greet("world");

const list = [3, 1, 2];
defer free(list);
list.push(4);
console.log("length", list.length);
