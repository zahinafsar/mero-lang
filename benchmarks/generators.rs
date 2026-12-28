struct Randoms {
    state: i32,
    left: i32,
}

impl Iterator for Randoms {
    type Item = i32;

    fn next(&mut self) -> Option<i32> {
        if self.left == 0 {
            return None;
        }
        self.left -= 1;
        self.state = (self.state * 75 + 74) % 65537;
        Some(self.state)
    }
}

fn main() {
    let randoms = Randoms { state: 1, left: 100000000 };
    let mut total: i64 = 0;
    for value in randoms.filter(|value| value % 2 == 0) {
        total += value as i64;
    }
    println!("{}", total);
}
