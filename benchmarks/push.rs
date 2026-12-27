fn main() {
    let mut total: i64 = 0;
    for round in 0..200 {
        let mut values: Vec<i32> = Vec::new();
        for i in 0..2000000 {
            values.push(i ^ round);
        }
        for value in &values {
            total += *value as i64;
        }
    }
    println!("{}", total);
}
