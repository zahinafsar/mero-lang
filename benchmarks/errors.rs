use std::error::Error;
use std::fmt;

#[derive(Debug)]
struct Rejected {
    code: i32,
}

impl fmt::Display for Rejected {
    fn fmt(&self, formatter: &mut fmt::Formatter) -> fmt::Result {
        write!(formatter, "rejected")
    }
}

impl Error for Rejected {}

fn check(value: i32) -> Result<i32, Box<dyn Error>> {
    if value % 10 == 0 {
        return Err(Box::new(Rejected { code: value % 7 }));
    }
    Ok(value % 13)
}

fn measure(value: i32) -> Result<i32, Box<dyn Error>> {
    Ok(check(value)? + check(value + 3)?)
}

fn main() {
    let mut total: i64 = 0;
    let mut state: i32 = 1;
    for _ in 0..50000000 {
        state = (state * 75 + 74) % 65537;
        match measure(state) {
            Ok(value) => total += value as i64,
            Err(error) => {
                if let Some(rejected) = error.downcast_ref::<Rejected>() {
                    total += rejected.code as i64;
                }
            }
        }
    }
    println!("{}", total);
}
