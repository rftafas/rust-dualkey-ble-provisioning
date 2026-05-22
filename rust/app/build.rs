use std::env;
use std::path::PathBuf;

fn main() {
    // Resolve absolute paths for linker scripts so the linker finds them regardless of CWD.
    // They live in dependency build output dirs (esp-hal → linkall.x, esp-radio deps → rom_functions.x).
    let out_dir = PathBuf::from(env::var("OUT_DIR").unwrap());
    // OUT_DIR is .../target/xtensa-esp32s3-none-elf/debug/build/app-xxx/out
    // Two parents up is the "build" dir that contains esp-hal-xxx/out, esp-radio-xxx/out, etc.
    let build_dir = out_dir
        .parent()
        .and_then(|p| p.parent())
        .expect("OUT_DIR has expected structure");

    let linkall = find_file_in_dir(build_dir, "linkall.x");
    let rom_functions = find_file_in_dir(build_dir, "rom_functions.x");

    if let Some(path) = linkall {
        println!("cargo:rustc-link-arg-bins=-T{}", path.display());
    } else {
        println!("cargo:rustc-link-arg-bins=-Tlinkall.x");
    }
    if let Some(path) = rom_functions {
        println!("cargo:rustc-link-arg-bins=-T{}", path.display());
    } else {
        println!("cargo:rustc-link-arg-bins=-Trom_functions.x");
    }
}

fn find_file_in_dir(dir: &std::path::Path, name: &str) -> Option<PathBuf> {
    let entries = std::fs::read_dir(dir).ok()?;
    for entry in entries.flatten() {
        let path = entry.path();
        if path.is_dir() {
            let found = find_file_in_dir(&path, name);
            if found.is_some() {
                return found;
            }
        } else if path.file_name().and_then(|n| n.to_str()) == Some(name) {
            return Some(path);
        }
    }
    None
}
