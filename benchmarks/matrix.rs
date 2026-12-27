const SIZE: i32 = 700;

fn create(seed: f64) -> Vec<f64> {
    let mut values = vec![0.0; (SIZE * SIZE) as usize];
    for i in 0..values.len() {
        values[i] = (i % 97) as f64 * seed;
    }
    values
}

fn multiply(a: &[f64], b: &[f64], result: &mut [f64]) {
    for row in 0..SIZE {
        for k in 0..SIZE {
            let factor = a[(row * SIZE + k) as usize];
            for column in 0..SIZE {
                result[(row * SIZE + column) as usize] += factor * b[(k * SIZE + column) as usize];
            }
        }
    }
}

fn main() {
    let a = create(1.5);
    let b = create(0.5);
    let mut result = vec![0.0; (SIZE * SIZE) as usize];
    for _ in 0..10 {
        multiply(&a, &b, &mut result);
    }
    println!("{} {}", result[0], result[(SIZE * SIZE - 1) as usize]);
}
