//! Compiles src/core and generates the Rust declarations from include/reco/reco.h.
use std::{env, fs, path::PathBuf};

fn main() {
    let root = PathBuf::from(env::var("CARGO_MANIFEST_DIR").unwrap()).join("../..");
    let include = root.join("include");
    let core = root.join("src/core");
    println!("cargo:rerun-if-changed={}", include.display());
    println!("cargo:rerun-if-changed={}", core.display());

    let mut sources: Vec<PathBuf> = fs::read_dir(&core)
        .expect("src/core is missing")
        .map(|entry| entry.unwrap().path())
        .filter(|path| path.extension().is_some_and(|ext| ext == "c"))
        .collect();
    sources.sort();

    // Compile first, so that libsodium comes after libreco on the linker line
    let sodium = pkg_config::Config::new()
        .cargo_metadata(false)
        .probe("libsodium")
        .expect("libsodium is missing");
    cc::Build::new()
        .std("c17")
        .warnings(true)
        .extra_warnings(true)
        .include(&include)
        .includes(&sodium.include_paths)
        .files(sources)
        .compile("reco");
    pkg_config::probe_library("libsodium").unwrap();

    bindgen::Builder::default()
        .header(include.join("reco/reco.h").to_string_lossy())
        .clang_arg(format!("-I{}", include.display()))
        .allowlist_item("(reco|RECO)_.*")
        .prepend_enum_name(false)
        .generate()
        .expect("could not read reco.h")
        .write_to_file(PathBuf::from(env::var("OUT_DIR").unwrap()).join("bindings.rs"))
        .unwrap();
}
