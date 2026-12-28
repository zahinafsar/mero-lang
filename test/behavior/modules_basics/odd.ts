import { isEven, evenName } from "./even.ts";

export function isOdd(value: number): boolean {
  if (value === 0) {
    return false;
  }
  return isEven(value - 1);
}

export function otherName(): string {
  return evenName;
}
