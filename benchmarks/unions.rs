enum Value {
    Number(f64),
    Text(&'static str),
    Flag(bool),
    Null,
}

fn create(index: i32) -> Value {
    match index * 7 % 5 {
        0 => Value::Number((index % 100) as f64),
        1 => Value::Text("text"),
        2 => Value::Flag(index % 2 == 0),
        3 => Value::Null,
        _ => Value::Number((index % 10) as f64 + 0.5),
    }
}

fn weigh(value: &Value) -> f64 {
    match value {
        Value::Number(number) => *number,
        Value::Text(text) => text.len() as f64,
        Value::Null => 1.0,
        Value::Flag(flag) => {
            if *flag {
                2.0
            } else {
                3.0
            }
        }
    }
}

fn main() {
    let mut values: Vec<Value> = Vec::new();
    for index in 0..100000 {
        values.push(create(index));
    }
    let mut total = 0.0;
    for _ in 0..3000 {
        for value in &values {
            total += weigh(value);
        }
    }
    println!("{}", total);
}
