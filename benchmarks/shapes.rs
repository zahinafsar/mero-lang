trait Shape {
    fn area(&self) -> f64;
}

struct Circle {
    radius: f64,
}

struct Rectangle {
    width: f64,
    height: f64,
}

impl Shape for Circle {
    fn area(&self) -> f64 {
        3.14159 * self.radius * self.radius
    }
}

impl Shape for Rectangle {
    fn area(&self) -> f64 {
        self.width * self.height
    }
}

fn main() {
    let mut shapes: Vec<Box<dyn Shape>> = Vec::new();
    for i in 0..100000 {
        if i * 7 % 3 == 0 {
            shapes.push(Box::new(Circle { radius: (i % 10) as f64 }));
        } else {
            shapes.push(Box::new(Rectangle { width: (i % 7) as f64, height: (i % 11) as f64 }));
        }
    }
    let mut total = 0.0;
    for _ in 0..3000 {
        for shape in &shapes {
            total += shape.area();
        }
    }
    println!("{}", total);
}
