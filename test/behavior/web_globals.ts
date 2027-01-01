using arena = createArena();
const previous = setAllocator(arena);
defer setAllocator(previous);
console.log(encodeURIComponent("a b&c=é/😀'()"), encodeURI("http://x.y/a b?q=é&r=1#h"), decodeURIComponent("a%20b%C3%A9%F0%9F%98%80"), decodeURI("%2F%20%3f"));
for (const bad of ["%", "%zz", "%C3", "%ff", "%ED%A0%80"]) {
  try { console.log(decodeURIComponent(bad)); } catch (error) { console.log(error.name, error.message); }
}
console.log(btoa("hello"), btoa("ab"), btoa("é"), atob("aGVsbG8="), atob(" aGVs bG8 "), atob("6Q=="), btoa(""));
try { btoa("😀"); } catch (error) { console.log(error.name, error.message); }
try { atob("a"); } catch (error) { console.log(error.name, error.message); }
console.log(new TextDecoder().decode(new TextEncoder().encode("héllo 😀")), new TextEncoder().encode("é😀").length);
const p = new URLSearchParams("?a=1&b=2&a=3&c=%20x+y&d&=e");
console.log(p.get("a"), p.getAll("a"), p.get("zz"), p.has("d"), p.size, p.toString(), `${p}`);
p.append("n", "ü &"); p.set("a", "9"); p.delete("b"); p.sort();
console.log(String(p));
for (const [k, v] of p) { console.log(k, v); }
p.forEach((value, key) => { console.log(key + value); });
console.log(new URLSearchParams({ x: "1", y: "z z" }).toString(), new URLSearchParams([["q", "1"], ["q", "2"]]).toString());
const u = new URL("https://user:pa%20ss@Example.com:8080/a/b/../c?x=1&y=2#frag");
console.log(u.href, u.origin, u.protocol, u.username, u.password, u.host, u.hostname, u.port, u.pathname, u.search, u.hash);
u.searchParams.set("x", "new value"); u.searchParams.append("z", "3");
console.log(u.href, u.search);
u.search = "?k=v"; console.log(u.searchParams.get("k"), u.searchParams.size);
u.port = "443"; u.pathname = "/p q"; u.hash = "é"; u.host = "other.org:99"; u.protocol = "http"; u.username = "me@"; u.password = "";
console.log(u.toString(), JSON.stringify({ at: u.href }), URL.canParse("nope"), URL.canParse("/x", "http://a.b"));
try { new URL("nope"); } catch (error) { console.log(error.name, error.message); }
