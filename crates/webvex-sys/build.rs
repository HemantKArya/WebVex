use std::env;
use std::path::PathBuf;
use std::process::Command;

fn main() {
    let manifest_dir = PathBuf::from(env::var("CARGO_MANIFEST_DIR").unwrap());
    let vendor_dir = manifest_dir.join("vendor");
    let header = vendor_dir.join("webvex.h");
    let loader_src = vendor_dir.join("webvex_loader.c");
    let out_dir = PathBuf::from(env::var("OUT_DIR").unwrap());
    let obj_path = out_dir.join("webvex_loader.o");
    let lib_path = out_dir.join("libwebvex_loader.a");

    println!("cargo:rerun-if-changed={}", header.display());
    println!("cargo:rerun-if-changed={}", loader_src.display());

    // Compile the vendored loader directly with cc/ar (self-contained for crates.io).
    let cc = env::var("CC").unwrap_or_else(|_| "cc".to_string());
    let ar = env::var("AR").unwrap_or_else(|_| "ar".to_string());

    let status = Command::new(&cc)
        .args([
            "-std=c11",
            "-O2",
            "-fPIC",
            "-Wall",
            "-Wextra",
            "-I",
            vendor_dir.to_str().unwrap(),
            "-c",
            loader_src.to_str().unwrap(),
            "-o",
            obj_path.to_str().unwrap(),
        ])
        .status()
        .expect("failed to invoke C compiler for webvex_loader.c");
    assert!(status.success(), "failed to compile webvex_loader.c");

    let status = Command::new(&ar)
        .args(["rcs", lib_path.to_str().unwrap(), obj_path.to_str().unwrap()])
        .status()
        .expect("failed to invoke ar for libwebvex_loader.a");
    assert!(status.success(), "failed to archive libwebvex_loader.a");

    println!("cargo:rustc-link-search=native={}", out_dir.display());
    println!("cargo:rustc-link-lib=static=webvex_loader");
    println!("cargo:rustc-link-lib=dl");
    println!("cargo:rustc-link-lib=pthread");
}
