import { basename, dirname, extname, join } from "trust:path";

using path = join("src", "../lib", "main.ts");
console.log(path);
console.log(dirname(path), basename(path), extname(path));
