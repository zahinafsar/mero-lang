export let lines = 0;
export const prefix = "> ";

export function log(text: string): void {
  lines++;
  console.log(prefix, text, lines);
}

export default function shout(text: string): string {
  return text + "!";
}

export { log as write, shout as loud };
