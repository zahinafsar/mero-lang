use std::fs::File;
use std::io::{BufWriter, Write};

fn main() {
    let path = std::env::temp_dir().join("rust-benchmark-write.txt");
    let mut writer = BufWriter::with_capacity(65536, File::create(&path).unwrap());
    for i in 0..20000000 {
        writeln!(writer, "line {}", i).unwrap();
    }
    writer.flush().unwrap();
    std::fs::remove_file(path).unwrap();
}
