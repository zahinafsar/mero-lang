fn sieve(limit: i32) -> i32 {
    let mut composite = vec![false; limit as usize + 1];
    let mut count = 0;
    for i in 2..=limit {
        if composite[i as usize] {
            continue;
        }
        count += 1;
        let mut j = i as i64 * i as i64;
        while j <= limit as i64 {
            composite[j as usize] = true;
            j += i as i64;
        }
    }
    count
}

fn main() {
    let mut total: i64 = 0;
    for _ in 0..20 {
        total += sieve(20000000) as i64;
    }
    println!("{}", total);
}
