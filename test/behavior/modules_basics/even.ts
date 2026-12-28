import { isOdd } from "./odd.ts";

export function isEven(value: number): boolean {
  if (value === 0) {
    return true;
  }
  return isOdd(value - 1);
}

export const evenName = "even";
