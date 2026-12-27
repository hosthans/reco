use std::{
    env, fs,
    path::{Path, PathBuf},
};

fn collect_sources(dir: &Path, sources: &mut Vec<PathBuf>) {
    for entry in fs::read_dir(dir).expect("src/core is missing") {
        let path = entry.unwrap().path();
        if path.is_dir() {
            collect_sources(&path, sources);
        } else if path.extension().is_some_and(|ext| ext == "c") {
            sources.push(path);
        }
    }
}

fn main() {
    let root = PathBuf::from(env::var("CARGO_MANIFEST_DIR").unwrap()).join("../..");
    let include = root.join("include");
    let core = root.join("src/core");
    println!("cargo:rerun-if-changed={}", include.display());
    println!("cargo:rerun-if-changed={}", core.display());

    let mut sources = Vec::new();
    collect_sources(&core, &mut sources);
    sources.sort();

    let sodium = pkg_config::Config::new()
        .cargo_metadata(false)
        .probe("libsodium")
        .expect("libsodium is missing");
    cc::Build::new()
        .std("c17")
        .warnings(true)
        .extra_warnings(true)
        .include(&include)
        .include(root.join("src"))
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
