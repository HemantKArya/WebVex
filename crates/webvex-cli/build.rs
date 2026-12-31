fn main() {
    println!("cargo:rerun-if-env-changed=WEBVEX_DEFAULT_REPO");
    if let Ok(repo) = std::env::var("WEBVEX_DEFAULT_REPO") {
        let trimmed = repo.trim();
        if !trimmed.is_empty() {
            println!("cargo:rustc-env=WEBVEX_COMPILED_REPO={trimmed}");
        }
    }
}
