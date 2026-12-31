use webvex::{runtime_info, verify_runtime_manifest, Environment, WebView};
use serde_json::{json, Value};
use std::env;
use std::fs;
use std::path::{Path, PathBuf};
use std::process::Command;
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};

fn print_help() {
    println!("WebVex CLI — Shared Evergreen Chromium WebView Runtime for Linux");
    println!();
    println!("USAGE:");
    println!("  webvex status [--json]                   Show installed Evergreen runtime details");
    println!("  webvex doctor                            Verify runtime, libraries, manifest, and ABI");
    println!("  webvex verify [--dir <p>] [--sig <s> --pubkey <k>]");
    println!("                                             Verify SHA-256 hashes (and optional OpenSSL sig)");
    println!("  webvex install [--from <dir>] [--version <tag>]");
    println!("                                             Install runtime locally or from GitHub Releases");
    println!("  webvex update [--from <dir>] [--version <tag>]");
    println!("                                             Verify SHA-256 & atomically update runtime");
    println!("  webvex rollback                          Roll back `current` symlink to `previous`");
    println!("  webvex version                           Print WebVex & Chromium versions");
    println!("  webvex run <url|file> [options]          Launch a lightweight Chromium webview");
    println!();
    println!("RUN OPTIONS:");
    println!("  --width <px>          Window/viewport width (default: 1280)");
    println!("  --height <px>         Window/viewport height (default: 800)");
    println!("  --title <text>        Window title");
    println!("  --headless            Run in offscreen rendering mode (no Xvfb required)");
    println!("  --software-gl         Force SwiftShader WebGL fallback");
    println!("  --no-sandbox          Disable Chromium sandbox (containers/CI only)");
    println!("  --screenshot <path>   Capture a PNG screenshot after load and exit");
    println!("  --pdf <path>          Export PDF after load and exit");
}

fn runtime_install_base() -> PathBuf {
    if let Ok(xdg) = env::var("XDG_DATA_HOME") {
        if !xdg.is_empty() {
            return PathBuf::from(xdg).join("webvex/runtime");
        }
    }
    let home = env::var("HOME").unwrap_or_else(|_| ".".into());
    PathBuf::from(home).join(".local/share/webvex/runtime")
}

fn compute_sha256(path: &Path) -> std::result::Result<String, String> {
    let out = Command::new("sha256sum")
        .arg(path)
        .output()
        .map_err(|e| format!("failed to run sha256sum: {e}"))?;
    if !out.status.success() {
        return Err(format!("sha256sum failed on {}", path.display()));
    }
    let s = String::from_utf8_lossy(&out.stdout);
    s.split_whitespace()
        .next()
        .map(|h| h.to_ascii_lowercase())
        .ok_or_else(|| "empty sha256sum output".into())
}

fn verify_manifest_hashes(runtime_dir: &Path) -> std::result::Result<Vec<(String, String)>, String> {
    let manifest_path = runtime_dir.join("manifest.json");
    let raw = fs::read_to_string(&manifest_path)
        .map_err(|e| format!("failed to read {}: {e}", manifest_path.display()))?;
    let val: Value = serde_json::from_str(&raw)
        .map_err(|e| format!("invalid manifest JSON: {e}"))?;
    let hashes = val
        .get("sha256")
        .and_then(|v| v.as_object())
        .ok_or_else(|| "manifest.json missing `sha256` map".to_string())?;

    let mut verified = Vec::new();
    for (filename, expected_val) in hashes {
        let expected = expected_val
            .as_str()
            .ok_or_else(|| format!("invalid hash entry for {filename}"))?
            .to_ascii_lowercase();
        let target = runtime_dir.join(filename);
        let actual = compute_sha256(&target)?;
        if actual != expected {
            return Err(format!(
                "SHA-256 mismatch for {filename}: expected {expected}, got {actual}"
            ));
        }
        verified.push((filename.clone(), actual));
    }
    Ok(verified)
}

fn verify_openssl_signature(manifest_path: &Path, sig_path: &Path, pubkey_path: &Path) -> std::result::Result<(), String> {
    let out = Command::new("openssl")
        .args([
            "dgst",
            "-sha256",
            "-verify",
            pubkey_path.to_str().unwrap_or(""),
            "-signature",
            sig_path.to_str().unwrap_or(""),
            manifest_path.to_str().unwrap_or(""),
        ])
        .output()
        .map_err(|e| format!("failed to run openssl: {e}"))?;
    if out.status.success() {
        Ok(())
    } else {
        Err(format!(
            "Signature verification failed: {}",
            String::from_utf8_lossy(&out.stderr).trim()
        ))
    }
}

fn cmd_verify(args: &[String]) -> i32 {
    let mut dir: Option<PathBuf> = None;
    let mut sig: Option<PathBuf> = None;
    let mut pubkey: Option<PathBuf> = None;

    let mut i = 0;
    while i < args.len() {
        match args[i].as_str() {
            "--dir" => { if let Some(v) = args.get(i + 1) { dir = Some(PathBuf::from(v)); i += 1; } }
            "--sig" => { if let Some(v) = args.get(i + 1) { sig = Some(PathBuf::from(v)); i += 1; } }
            "--pubkey" => { if let Some(v) = args.get(i + 1) { pubkey = Some(PathBuf::from(v)); i += 1; } }
            _ => {}
        }
        i += 1;
    }

    let target_dir = dir.unwrap_or_else(|| {
        runtime_info()
            .map(|i| PathBuf::from(i.runtime_path))
            .unwrap_or_else(|_| runtime_install_base().join("current"))
    });

    println!("Verifying WebVex runtime at {}...", target_dir.display());
    if !verify_runtime_manifest(&target_dir) {
        eprintln!("[FAIL] Required files or manifest.json missing");
        return 1;
    }
    match verify_manifest_hashes(&target_dir) {
        Ok(list) => {
            for (name, hash) in list {
                println!("[ OK ] SHA-256 verified: {name} ({}...)", &hash[..12.min(hash.len())]);
            }
        }
        Err(e) => {
            eprintln!("[FAIL] {e}");
            return 1;
        }
    }

    if let (Some(s), Some(k)) = (sig, pubkey) {
        let manifest_path = target_dir.join("manifest.json");
        match verify_openssl_signature(&manifest_path, &s, &k) {
            Ok(()) => println!("[ OK ] Detached OpenSSL signature verified"),
            Err(e) => {
                eprintln!("[FAIL] {e}");
                return 1;
            }
        }
    }

    println!("All integrity checks passed.");
    0
}

fn cmd_status(args: &[String]) -> i32 {
    let as_json = args.iter().any(|a| a == "--json");
    match runtime_info() {
        Ok(info) => {
            if as_json {
                println!(
                    "{}",
                    serde_json::to_string_pretty(&json!({
                        "installed": true,
                        "webvexVersion": info.webvex_version,
                        "chromiumVersion": info.chromium_version,
                        "cefVersion": info.cef_version,
                        "abiVersion": info.abi_version,
                        "runtimePath": info.runtime_path,
                    }))
                    .unwrap_or_default()
                );
            } else {
                println!("WebVex Evergreen Runtime: INSTALLED");
                println!("  WebVex Version : {}", info.webvex_version);
                println!("  Chromium Version : {}", info.chromium_version);
                println!("  CEF Version      : {}", info.cef_version);
                println!("  ABI Version      : {}", info.abi_version);
                println!("  Runtime Path     : {}", info.runtime_path);
            }
            0
        }
        Err(e) => {
            if as_json {
                println!("{}", json!({ "installed": false, "error": e.to_string() }));
            } else {
                eprintln!("WebVex Evergreen Runtime: NOT FOUND");
                eprintln!("  {e}");
            }
            1
        }
    }
}

fn cmd_doctor() -> i32 {
    println!("=== WebVex Doctor ===");
    let info = match runtime_info() {
        Ok(i) => i,
        Err(e) => {
            println!("[FAIL] Runtime discovery: {e}");
            return 1;
        }
    };
    println!("[ OK ] Runtime found at {}", info.runtime_path);
    println!("[ OK ] ABI version v{} matches loader", info.abi_version);
    println!("[ OK ] Chromium {} (CEF {})", info.chromium_version, info.cef_version);

    let rt_path = Path::new(&info.runtime_path);
    if verify_runtime_manifest(rt_path) {
        println!("[ OK ] Manifest & required runtime files verified");
    } else {
        println!("[FAIL] Manifest verification failed at {}", rt_path.display());
        return 1;
    }

    match verify_manifest_hashes(rt_path) {
        Ok(list) => println!("[ OK ] SHA-256 verified for {} runtime artifacts", list.len()),
        Err(e) => {
            println!("[FAIL] Integrity check: {e}");
            return 1;
        }
    }

    let dpy = env::var("DISPLAY").ok();
    let wl = env::var("WAYLAND_DISPLAY").ok();
    let mode = if wl.as_deref().unwrap_or("").is_empty() && dpy.as_deref().unwrap_or("").is_empty() {
        "headless (no Xvfb needed)"
    } else if !wl.as_deref().unwrap_or("").is_empty() {
        "wayland (with X11 fallback if DISPLAY set)"
    } else {
        "x11"
    };
    println!("[ OK ] Display backend: {mode} (DISPLAY={dpy:?} WAYLAND_DISPLAY={wl:?})");
    println!("[ OK ] Desktop theme detected: {:?}", webvex::portal::detect_color_scheme());
    println!("\nAll checks passed.");
    0
}

fn atomic_activate(src: &Path) -> i32 {
    if !verify_runtime_manifest(src) {
        eprintln!("Source directory failed manifest verification: {}", src.display());
        return 1;
    }
    if let Err(e) = verify_manifest_hashes(src) {
        eprintln!("Source directory failed SHA-256 verification: {e}");
        return 1;
    }
    let base = runtime_install_base();
    let current = base.join("current");
    let previous = base.join("previous");
    let tmp = base.join(format!(".current.tmp.{}", std::process::id()));
    let _ = fs::create_dir_all(&base);
    if current.exists() {
        if let Ok(prev_target) = fs::canonicalize(&current) {
            let _ = fs::remove_file(&previous);
            let _ = std::os::unix::fs::symlink(prev_target, &previous);
        }
    }
    let canon_src = match fs::canonicalize(src) {
        Ok(p) => p,
        Err(e) => {
            eprintln!("Failed to resolve source directory: {e}");
            return 1;
        }
    };
    let _ = fs::remove_file(&tmp);
    if let Err(e) = std::os::unix::fs::symlink(&canon_src, &tmp) {
        eprintln!("Failed to create symlink: {e}");
        return 1;
    }
    if let Err(e) = fs::rename(&tmp, &current) {
        eprintln!("Atomic symlink swap failed: {e}");
        let _ = fs::remove_file(&tmp);
        return 1;
    }
    println!("Activated verified runtime: {} -> {}", current.display(), canon_src.display());
    0
}

fn resolve_repo() -> std::result::Result<String, String> {
    if let Ok(repo) = env::var("WEBVEX_REPO") {
        let trimmed = repo.trim();
        if !trimmed.is_empty() {
            return Ok(trimmed.to_string());
        }
    }
    if let Some(compiled) = option_env!("WEBVEX_COMPILED_REPO") {
        let trimmed = compiled.trim();
        if !trimmed.is_empty() {
            return Ok(trimmed.to_string());
        }
    }
    if let Ok(raw) = fs::read_to_string("/etc/webvex/repo") {
        let trimmed = raw.lines().next().unwrap_or("").trim();
        if !trimmed.is_empty() {
            return Ok(trimmed.to_string());
        }
    }
    Err("No upstream repository configured. Set WEBVEX_REPO=<owner/repo> or pass --from <dir>.".into())
}

fn download_and_install_remote(tag_override: Option<String>) -> i32 {
    let repo = match resolve_repo() {
        Ok(r) => r,
        Err(msg) => {
            eprintln!("{msg}");
            return 1;
        }
    };
    let arch_tag = match env::consts::ARCH {
        "x86_64" => "x86_64",
        "aarch64" => "arm64",
        other => {
            eprintln!("Unsupported architecture: {other}");
            return 1;
        }
    };

    let tag = match tag_override {
        Some(t) if t.starts_with('v') => t,
        Some(t) => format!("v{t}"),
        None => {
            let api_url = format!("https://api.github.com/repos/{repo}/releases/latest");
            let out = match Command::new("curl").args(["-fsSL", &api_url]).output() {
                Ok(o) if o.status.success() => o,
                _ => {
                    eprintln!("Failed to query latest release from {api_url}");
                    return 1;
                }
            };
            let parsed: Value = match serde_json::from_slice(&out.stdout) {
                Ok(v) => v,
                Err(e) => {
                    eprintln!("Invalid release metadata JSON: {e}");
                    return 1;
                }
            };
            match parsed.get("tag_name").and_then(|v| v.as_str()) {
                Some(s) if !s.is_empty() => s.to_string(),
                _ => {
                    eprintln!("No tag_name found in latest release metadata for {repo}");
                    return 1;
                }
            }
        }
    };

    let ver = tag.strip_prefix('v').unwrap_or(&tag);
    let rt_asset = format!("webvex-runtime-{tag}-linux-{arch_tag}.tar.zst");
    let base_url = format!("https://github.com/{repo}/releases/download/{tag}");
    let tmp_dir = env::temp_dir().join(format!("webvex-dl-{}", std::process::id()));
    let _ = fs::remove_dir_all(&tmp_dir);
    if let Err(e) = fs::create_dir_all(&tmp_dir) {
        eprintln!("Failed to create temp directory: {e}");
        return 1;
    }

    let sums_path = tmp_dir.join("SHA256SUMS");
    let archive_path = tmp_dir.join(&rt_asset);
    println!("Downloading {rt_asset} from {repo} ({tag})...");

    let dl_sums = Command::new("curl")
        .args(["-fsSL", &format!("{base_url}/SHA256SUMS"), "-o"])
        .arg(&sums_path)
        .status();
    let dl_rt = Command::new("curl")
        .args(["-fsSL", &format!("{base_url}/{rt_asset}"), "-o"])
        .arg(&archive_path)
        .status();

    if !matches!(dl_sums, Ok(s) if s.success()) || !matches!(dl_rt, Ok(s) if s.success()) {
        eprintln!("Failed to download runtime release assets from {base_url}");
        let _ = fs::remove_dir_all(&tmp_dir);
        return 1;
    }

    // Verify archive digest against published SHA256SUMS before extracting.
    let sums_text = fs::read_to_string(&sums_path).unwrap_or_default();
    let expected = sums_text.lines().find_map(|line| {
        let mut parts = line.split_whitespace();
        let hash = parts.next()?;
        let name = parts.next()?.trim_start_matches('*');
        if name == rt_asset { Some(hash.to_ascii_lowercase()) } else { None }
    });
    match (expected, compute_sha256(&archive_path)) {
        (Some(exp), Ok(act)) if exp == act => {
            println!("[ OK ] SHA-256 verified: {rt_asset}");
        }
        (Some(exp), Ok(act)) => {
            eprintln!("SHA-256 mismatch for {rt_asset}: expected {exp}, got {act}");
            let _ = fs::remove_dir_all(&tmp_dir);
            return 1;
        }
        _ => {
            eprintln!("Could not verify {rt_asset} against SHA256SUMS");
            let _ = fs::remove_dir_all(&tmp_dir);
            return 1;
        }
    }

    let rt_base = runtime_install_base();
    if let Err(e) = fs::create_dir_all(&rt_base) {
        eprintln!("Failed to create {}: {e}", rt_base.display());
        let _ = fs::remove_dir_all(&tmp_dir);
        return 1;
    }

    let extract = Command::new("tar")
        .args(["--zstd", "-xf"])
        .arg(&archive_path)
        .arg("-C")
        .arg(&rt_base)
        .status();
    let _ = fs::remove_dir_all(&tmp_dir);

    if !matches!(extract, Ok(s) if s.success()) {
        eprintln!("Failed to extract {rt_asset} (ensure `zstd` is installed)");
        return 1;
    }

    atomic_activate(&rt_base.join(ver))
}

fn cmd_install_or_update(args: &[String]) -> i32 {
    let mut from_dir: Option<PathBuf> = None;
    let mut version: Option<String> = None;
    let mut i = 0;
    while i < args.len() {
        match args[i].as_str() {
            "--from" => {
                if let Some(v) = args.get(i + 1) {
                    from_dir = Some(PathBuf::from(v));
                    i += 1;
                }
            }
            "--version" => {
                if let Some(v) = args.get(i + 1) {
                    version = Some(v.clone());
                    i += 1;
                }
            }
            _ => {}
        }
        i += 1;
    }
    if let Some(src) = from_dir {
        atomic_activate(&src)
    } else {
        download_and_install_remote(version)
    }
}

fn cmd_rollback() -> i32 {
    let base = runtime_install_base();
    let current = base.join("current");
    let previous = base.join("previous");
    let tmp = base.join(format!(".current.tmp.{}", std::process::id()));
    if !previous.exists() {
        eprintln!("No previous runtime version recorded at {}", previous.display());
        return 1;
    }
    let Ok(prev_target) = fs::canonicalize(&previous) else {
        eprintln!("Previous symlink target is invalid");
        return 1;
    };
    let _ = fs::remove_file(&tmp);
    if let Err(e) = std::os::unix::fs::symlink(&prev_target, &tmp) {
        eprintln!("Failed to create rollback symlink: {e}");
        return 1;
    }
    if let Err(e) = fs::rename(&tmp, &current) {
        eprintln!("Atomic rollback swap failed: {e}");
        return 1;
    }
    println!("Rolled back runtime: {} -> {}", current.display(), prev_target.display());
    0
}

fn cmd_run(args: &[String]) -> i32 {
    if args.is_empty() {
        eprintln!("Missing URL or file path.");
        print_help();
        return 1;
    }

    let mut target = args[0].clone();
    if !target.contains("://") && Path::new(&target).exists() {
        if let Ok(canon) = fs::canonicalize(&target) {
            target = format!("file://{}", canon.display());
        }
    }

    let mut width = 1280i32;
    let mut height = 800i32;
    let mut title = String::from("WebVex");
    let mut headless = false;
    let mut software_gl = false;
    let mut no_sandbox = false;
    let mut screenshot: Option<String> = None;
    let mut pdf: Option<String> = None;

    let mut i = 1;
    while i < args.len() {
        match args[i].as_str() {
            "--width" => { if let Some(v) = args.get(i + 1) { width = v.parse().unwrap_or(1280); i += 1; } }
            "--height" => { if let Some(v) = args.get(i + 1) { height = v.parse().unwrap_or(800); i += 1; } }
            "--title" => { if let Some(v) = args.get(i + 1) { title = v.clone(); i += 1; } }
            "--headless" => headless = true,
            "--software-gl" => software_gl = true,
            "--no-sandbox" => no_sandbox = true,
            "--screenshot" => { if let Some(v) = args.get(i + 1) { screenshot = Some(v.clone()); i += 1; } }
            "--pdf" => { if let Some(v) = args.get(i + 1) { pdf = Some(v.clone()); i += 1; } }
            _ => {}
        }
        i += 1;
    }

    let env = match Environment::builder()
        .headless_osr(headless)
        .software_gl(software_gl || headless)
        .disable_gpu_sandbox(no_sandbox)
        .build()
    {
        Ok(e) => e,
        Err(e) => {
            eprintln!("Failed to initialize WebVex: {e}");
            if runtime_info().is_err() {
                eprintln!("Hint: run 'webvex install' to download and activate the shared WebVex runtime.");
            }
            return 1;
        }
    };

    let loaded = Arc::new(Mutex::new(false));
    let loaded_cb = loaded.clone();

    let wv = match WebView::builder()
        .title(&title)
        .size(width, height)
        .headless_osr(headless)
        .url(&target)
        .on_load_end(move |_u, _status| {
            *loaded_cb.lock().unwrap() = true;
        })
        .build(&env)
    {
        Ok(w) => w,
        Err(e) => {
            eprintln!("Failed to create WebView: {e}");
            return 1;
        }
    };

    if screenshot.is_none() && pdf.is_none() {
        env.run();
        drop(wv);
        return 0;
    }

    let start = Instant::now();
    let mut waited_after_load: Option<Instant> = None;
    let remaining = Arc::new(std::sync::atomic::AtomicUsize::new(
        usize::from(screenshot.is_some()) + usize::from(pdf.is_some()),
    ));
    let any_failed = Arc::new(std::sync::atomic::AtomicBool::new(false));
    let mut triggered = false;

    while remaining.load(std::sync::atomic::Ordering::SeqCst) > 0
        && start.elapsed() < Duration::from_secs(30)
    {
        env.poll();
        if *loaded.lock().unwrap() {
            let t0 = *waited_after_load.get_or_insert_with(Instant::now);
            if !triggered && t0.elapsed() >= Duration::from_millis(800) {
                triggered = true;
                if let Some(path) = &screenshot {
                    let rem_cb = remaining.clone();
                    let fail_cb = any_failed.clone();
                    let _ = wv.capture_png(path, move |res| {
                        match res {
                            Ok(p) => println!("Saved screenshot: {p}"),
                            Err(e) => {
                                eprintln!("Screenshot failed: {e}");
                                fail_cb.store(true, std::sync::atomic::Ordering::SeqCst);
                            }
                        }
                        rem_cb.fetch_sub(1, std::sync::atomic::Ordering::SeqCst);
                    });
                }
                if let Some(path) = &pdf {
                    let rem_cb = remaining.clone();
                    let fail_cb = any_failed.clone();
                    let _ = wv.print_pdf(path, true, true, move |res| {
                        match res {
                            Ok(p) => println!("Saved PDF: {p}"),
                            Err(e) => {
                                eprintln!("PDF export failed: {e}");
                                fail_cb.store(true, std::sync::atomic::Ordering::SeqCst);
                            }
                        }
                        rem_cb.fetch_sub(1, std::sync::atomic::Ordering::SeqCst);
                    });
                }
            }
        }
        std::thread::sleep(Duration::from_millis(16));
    }

    drop(wv);
    if remaining.load(std::sync::atomic::Ordering::SeqCst) == 0
        && !any_failed.load(std::sync::atomic::Ordering::SeqCst)
    {
        0
    } else {
        1
    }
}

fn main() {
    let args: Vec<String> = env::args().collect();
    let cmd = args.get(1).map(|s| s.as_str()).unwrap_or("status");
    let code = match cmd {
        "status" => cmd_status(&args[2..]),
        "doctor" => cmd_doctor(),
        "verify" => cmd_verify(&args[2..]),
        "install" | "update" => cmd_install_or_update(&args[2..]),
        "rollback" => cmd_rollback(),
        "version" | "--version" | "-V" => {
            if let Ok(info) = runtime_info() {
                println!(
                    "webvex {} (chromium {}, abi v{})",
                    info.webvex_version, info.chromium_version, info.abi_version
                );
                0
            } else {
                println!("webvex 0.0.2 (runtime not installed)");
                1
            }
        }
        "run" => cmd_run(&args[2..]),
        "help" | "--help" | "-h" => { print_help(); 0 }
        _ => { eprintln!("Unknown command: {cmd}"); print_help(); 1 }
    };
    std::process::exit(code);
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn verifies_valid_and_tampered_manifest_hashes() {
        let dir = env::temp_dir().join(format!("wv_cli_test_{}", std::process::id()));
        let _ = fs::remove_dir_all(&dir);
        fs::create_dir_all(&dir).unwrap();
        let file = dir.join("hello.bin");
        fs::write(&file, b"webvex").unwrap();
        let digest = compute_sha256(&file).unwrap();
        fs::write(
            dir.join("manifest.json"),
            json!({ "sha256": { "hello.bin": digest } }).to_string(),
        )
        .unwrap();
        assert!(verify_manifest_hashes(&dir).is_ok());

        // Tamper with the file to confirm hash verification rejects it.
        fs::write(&file, b"tampered").unwrap();
        assert!(verify_manifest_hashes(&dir).is_err());
        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    fn resolve_repo_respects_env_var() {
        env::set_var("WEBVEX_REPO", "example-org/webvex");
        assert_eq!(resolve_repo().unwrap(), "example-org/webvex");
        env::remove_var("WEBVEX_REPO");
    }
}
