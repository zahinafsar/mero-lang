use std::collections::HashMap;

fn main() {
    let mut counts: HashMap<i32, i32> = HashMap::new();
    let mut state: i64 = 1;
    for _ in 0..10000000 {
        state = (state * 48271) % 2147483647;
        let key = (state % 1000000) as i32;
        *counts.entry(key).or_insert(0) += 1;
    }
    let mut found: i64 = 0;
    for key in 0..2000000 {
        if counts.contains_key(&key) {
            found += 1;
        }
    }
    let mut total: i64 = 0;
    for (key, count) in &counts {
        total += *key as i64 * *count as i64;
    }
    println!("{} {} {}", counts.len(), found, total);
}
