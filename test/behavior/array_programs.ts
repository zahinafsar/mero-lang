function sieve(limit: number32): number32 {
  using composite = new Array<boolean>(limit + 1);
  let count: number32 = 0;
  for (let i: number32 = 2; i <= limit; i++) {
    if (composite[i]) {
      continue;
    }
    count++;
    for (let j = i + i; j <= limit; j += i) {
      composite[j] = true;
    }
  }
  return count;
}
console.log(sieve(10000));
function reverse(text: string): string {
  using letters = text.split("");
  using flipped: string[] = [];
  while (letters.length > 0) {
    flipped.push(letters.pop()!);
  }
  return flipped.join("");
}
using backwards = reverse("stressed");
console.log(backwards);
function shadow(free: number, String: number): number {
  return free + String;
}
console.log(shadow(1, 2));
