use std::fs::File;
use std::io::{BufRead, BufReader, BufWriter, Write};

fn main() {
    let path = std::env::temp_dir().join("rust-benchmark-read.txt");
    let mut writer = BufWriter::with_capacity(65536, File::create(&path).unwrap());
    for i in 0..1000000 {
        writeln!(writer, "line {}", i).unwrap();
    }
    writer.flush().unwrap();

    let mut lines: i64 = 0;
    let mut total: i64 = 0;
    for _ in 0..30 {
        let mut reader = BufReader::with_capacity(65536, File::open(&path).unwrap());
        let mut line = String::new();
        while reader.read_line(&mut line).unwrap() > 0 {
            lines += 1;
            total += line.trim_end_matches('\n').len() as i64;
            line.clear();
        }
    }
    println!("{} {}", lines, total);
    std::fs::remove_file(path).unwrap();
}
