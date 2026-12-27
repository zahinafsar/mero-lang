fn main() {
    let mut total: i64 = 0;
    for i in 0..10000000 {
        let line = format!("user-{},{},active", i, i % 100);
        let comma = line.find(",").unwrap();
        if line[comma + 1..].starts_with("4") {
            total += line.len() as i64;
        }
    }
    println!("{}", total);
}
