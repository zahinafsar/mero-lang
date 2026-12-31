import { basename, dirname, extname, isAbsolute, join, normalize, relative } from "trust:path";

const arena = createArena();
const outer = setAllocator(arena);
const samples = ["/a/b.txt", "a/b/", "/", "", "a", ".hidden", "a.b.c", "../x/./y//z", "/..", "a/..", "x.", "//a", "a//b", "..", "/a/b/../../.."];
for (const path of samples) {
  console.log(`[${path}]`, dirname(path), `[${basename(path)}]`, `[${extname(path)}]`, isAbsolute(path));
  const clean = normalize(path);
  console.log(clean);
}
console.log(basename("/a/b.txt", ".txt"), basename("b.txt", "b.txt"));
console.log(`${join("a", "../b", "c.txt")} ${join("/a", "/b")} ${join("a", "", "b")} ${join("", "")}`);
for (const pair of [["/a/b/c", "/a/d"], ["/a", "/a/b"], ["/a", "/a"], ["/", "/x/y"], ["/x/y", "/"]]) {
  console.log(`[${relative(pair[0], pair[1])}]`);
}
setAllocator(outer);
free(arena);
