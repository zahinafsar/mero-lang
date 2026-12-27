type Id = number32;
type Pair = { left: Id; right: Id };
type Pairs = Pair[];
type Combine = (pair: Pair) => Id;
type Name = string;
const add: Combine = pair => pair.left + pair.right;
const list: Pairs = [{ left: 1, right: 2 }, { left: 3, right: 4 }];
const name: Name = "sum";
for (const pair of list) {
  console.log(name, add(pair));
  free(pair);
}
free(list);
