fn main() {
    let mut seed: u32 = 12345;
    let mut check = 0.0;
    for _ in 0..10 {
        let mut values: Vec<f64> = Vec::new();
        for _ in 0..1000000 {
            seed = seed.wrapping_mul(1664525).wrapping_add(1013904223);
            values.push(seed as f64);
        }
        values.sort_by(|a, b| a.partial_cmp(b).unwrap());
        check += values[500000];
    }
    println!("{}", check);
}
