export interface TerminalLine {
  kind: "command" | "output" | "error" | "accent";
  text: string;
}
