class Account {
  private balance = 0;
  protected owner = "nobody";
  deposit(amount: number): void { this.balance += amount; }
  isRicher(other: Account): boolean { return this.balance > other.balance; }
  each(): number {
    using read = (): number => this.balance;
    return read();
  }
  static peek(account: Account): number { return account.balance; }
}
class Savings extends Account {
  rename(name: string): string {
    this.owner = name;
    return this.owner;
  }
}
using a = new Account();
using b = new Savings();
a.deposit(5);
b.deposit(7);
console.log(a.isRicher(b), b.isRicher(a), Account.peek(b), a.each(), b.rename("me"));
