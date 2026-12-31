import { basename, dirname, isAbsolute, join, normalize, relative, resolve } from "trust:path";

const arena = createArena();
const outer = setAllocator(arena);
for (const path of ["C:\\a\\b.txt", "C:/a/", "C:/", "C:", "C:a", "\\\\server\\share\\x", "a\\..\\b", "\\a"]) {
  console.log(`[${path}]`, dirname(path), `[${basename(path)}]`, isAbsolute(path), normalize(path));
}
console.log(join("C:\\a", "..", "b"), resolve("C:/x", "y\\z"), resolve("C:/x/y", "/z"), resolve("C:/x", "D:/w/"));
console.log(relative("C:/a/b", "c:/A/d"), relative("C:/a", "D:/b"), `[${relative("C:/a", "c:/A")}]`);
setAllocator(outer);
free(arena);
