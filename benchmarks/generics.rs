struct Heap<T> {
    items: Vec<T>,
}

impl<T: PartialOrd + Copy> Heap<T> {
    fn push(&mut self, item: T) {
        let items = &mut self.items;
        items.push(item);
        let mut index = items.len() - 1;
        while index > 0 {
            let parent = (index - 1) / 2;
            if items[parent] <= items[index] {
                return;
            }
            items.swap(parent, index);
            index = parent;
        }
    }

    fn pop(&mut self) -> T {
        let items = &mut self.items;
        let top = items[0];
        let last = items.pop().unwrap();
        let count = items.len();
        if count == 0 {
            return top;
        }
        items[0] = last;
        let mut index = 0;
        loop {
            let mut child = index * 2 + 1;
            if child >= count {
                return top;
            }
            if child + 1 < count && items[child + 1] < items[child] {
                child += 1;
            }
            if items[index] <= items[child] {
                return top;
            }
            items.swap(child, index);
            index = child;
        }
    }
}

fn main() {
    let mut whole: Heap<i64> = Heap { items: Vec::new() };
    let mut floats: Heap<f64> = Heap { items: Vec::new() };
    let mut seed: i64 = 42;
    for _ in 0..1000000 {
        seed = (seed * 1103515245 + 12345) % 2147483648;
        whole.push(seed);
        floats.push(seed as f64 / 2.0);
    }
    let mut checksum: i64 = 0;
    let mut total = 0.0;
    let mut position: i64 = 0;
    while !whole.items.is_empty() {
        position += 1;
        checksum = (checksum * 31 + whole.pop()) % 1000000007;
        total += floats.pop() * (position % 3) as f64;
    }
    println!("{} {}", checksum, total);
}
