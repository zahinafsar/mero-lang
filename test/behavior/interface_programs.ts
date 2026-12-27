interface Animal { sound(): string }
class Dog implements Animal { sound(): string { return "woof" } }
class Cat implements Animal { sound(): string { return "meow" } }
using d = new Dog(), c = new Cat()
function pick(isDog: boolean): Animal { return isDog ? d : c }
console.log(pick(true).sound(), pick(false).sound())
const which: Animal = d.sound() === "woof" ? c : d
console.log(which.sound())
interface Odd { class: number; default: string; get: boolean; static: number; type: string; length: number }
using odd: Odd = { class: 1, default: "d", get: true, static: 4, type: "t", length: 9 }
console.log(odd.class, odd.default, odd.get, odd.static, odd.type, odd.length)
class List { private items: number[] = []
  length = 0
  push(n: number): List { this.items.push(n); this.length++; return this }
  map(f: (n: number) => number): number { return this.items.reduce((s, n) => s + f(n), 0) }
  get last(): number { return this.items[this.length - 1] }
  dispose(): void { free(this.items) }
}
using list = new List()
list.push(1).push(2).push(3)
console.log(list.map(n => n * n), list.length)
const { last, length: size } = list
console.log(last, size)
using empty = {}
console.log(empty === empty)
