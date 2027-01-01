class Stack {
  private items: number[] = [];
  push(value: number): void { this.items.push(value); }
  pop(): number { return this.items.pop()!; }
  get size(): number { return this.items.length; }
  dispose(): void { free(this.items); }
}
enum Kind { Number, Operator }
interface Token { kind: Kind; value: number; symbol: string }
function tokenize(text: string): Token[] {
  const tokens: Token[] = [];
  let i = 0;
  while (i < text.length) {
    const code = text.charCodeAt(i);
    if (code >= 48 && code <= 57) {
      let value = 0;
      while (i < text.length && text.charCodeAt(i) >= 48 && text.charCodeAt(i) <= 57) {
        value = value * 10 + text.charCodeAt(i) - 48;
        i++;
      }
      tokens.push({ kind: Kind.Number, value, symbol: "" });
      continue;
    }
    if (code !== 32) {
      tokens.push({ kind: Kind.Operator, value: 0, symbol: text.slice(i, i + 1) });
    }
    i++;
  }
  return tokens;
}
function evaluate(text: string): number {
  using tokens = tokenize(text);
  const stack = new Stack();
  for (const { kind, value, symbol } of tokens) {
    if (kind === Kind.Number) {
      stack.push(value);
      continue;
    }
    const right = stack.pop();
    const left = stack.pop();
    switch (symbol) {
      case "+": stack.push(left + right); break;
      case "-": stack.push(left - right); break;
      case "*": stack.push(left * right); break;
      default: stack.push(left / right);
    }
  }
  const result = stack.pop();
  console.log(stack.size);
  free(stack);
  tokens.forEach(token => free(token));
  return result;
}
console.log(evaluate("3 4 + 2 * 7 /"), evaluate("100 5 - 19 /"));
