export { delay } from "trust:promise";

declare function monotonicTime(): number;
declare function pauseFor(milliseconds: number): boolean;

export { monotonicTime as now };

export function sleep(milliseconds: number): boolean {
  return pauseFor(milliseconds);
}
