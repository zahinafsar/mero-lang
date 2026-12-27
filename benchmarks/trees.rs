struct Tree {
    children: Box<Vec<Box<Tree>>>,
    value: f64,
}

fn build(depth: i32) -> Box<Tree> {
    let mut tree = Box::new(Tree { children: Box::new(Vec::new()), value: depth as f64 });
    if depth > 0 {
        tree.children.push(build(depth - 1));
        tree.children.push(build(depth - 1));
    }
    tree
}

fn sum(tree: &Tree) -> f64 {
    let mut total = tree.value;
    for child in tree.children.iter() {
        total += sum(child);
    }
    total
}

fn main() {
    let mut total = 0.0;
    for _ in 0..60 {
        let tree = build(16);
        total += sum(&tree);
    }
    println!("{}", total);
}
