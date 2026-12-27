fn main() {
    let mut values: Vec<f64> = Vec::new();
    for i in 0..1000000 {
        values.push((i % 1000) as f64);
    }
    let mut total = 0.0;
    for round in 0..200 {
        let scaled: Vec<f64> = values.iter().map(|value| value * 1.5 + round as f64).collect();
        let kept: Vec<f64> = scaled.iter().copied().filter(|value| *value > 500.0).collect();
        total += kept.iter().fold(0.0, |sum, value| sum + value);
    }
    println!("{}", total);
}
