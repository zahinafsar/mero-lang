export default (value: number): number => value * 3;

export let counter = 1;

export function bump(): number {
  counter += 1;
  return counter;
}
