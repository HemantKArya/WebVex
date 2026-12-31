//! Linux desktop portal integration (xdg-desktop-portal color-scheme & native file dialogs).
//! Zero extra C dependencies: uses `gdbus` / `zenity` / `kdialog` when available.

use std::env;
use std::path::PathBuf;
use std::process::Command;

#[derive(Debug, Clone, Copy, PartialEq, Eq, serde::Serialize)]
#[serde(rename_all = "lowercase")]
pub enum ColorScheme {
    Dark,
    Light,
    NoPreference,
}

#[derive(Debug, Clone, Default)]
pub struct FileDialogOptions {
    pub title: Option<String>,
    pub default_path: Option<PathBuf>,
    pub multiple: bool,
    pub directory: bool,
    pub filters: Vec<String>,
}

/// Parses `org.freedesktop.portal.Settings.Read` gdbus output like `(<uint32 1>,)`.
pub fn parse_portal_color_scheme(gdbus_output: &str) -> ColorScheme {
    if gdbus_output.contains("uint32 1") {
        ColorScheme::Dark
    } else if gdbus_output.contains("uint32 2") {
        ColorScheme::Light
    } else {
        ColorScheme::NoPreference
    }
}

/// Parses newline-delimited dialog paths.
pub fn parse_dialog_paths(stdout: &str) -> Vec<PathBuf> {
    stdout
        .lines()
        .map(str::trim)
        .filter(|l| !l.is_empty())
        .map(PathBuf::from)
        .collect()
}

/// Detects the user's preferred desktop color scheme via xdg-desktop-portal, with fallbacks.
pub fn detect_color_scheme() -> ColorScheme {
    if let Ok(out) = Command::new("gdbus")
        .args([
            "call",
            "--session",
            "--dest",
            "org.freedesktop.portal.Desktop",
            "--object-path",
            "/org/freedesktop/portal/desktop",
            "--method",
            "org.freedesktop.portal.Settings.Read",
            "org.freedesktop.appearance",
            "color-scheme",
        ])
        .output()
    {
        if out.status.success() {
            let s = String::from_utf8_lossy(&out.stdout);
            let parsed = parse_portal_color_scheme(&s);
            if parsed != ColorScheme::NoPreference {
                return parsed;
            }
        }
    }

    if let Ok(theme) = env::var("GTK_THEME") {
        if theme.to_ascii_lowercase().contains("dark") {
            return ColorScheme::Dark;
        }
    }

    if let Ok(out) = Command::new("gsettings")
        .args(["get", "org.gnome.desktop.interface", "color-scheme"])
        .output()
    {
        if out.status.success() {
            let s = String::from_utf8_lossy(&out.stdout).to_ascii_lowercase();
            if s.contains("dark") {
                return ColorScheme::Dark;
            }
            if s.contains("light") {
                return ColorScheme::Light;
            }
        }
    }

    ColorScheme::NoPreference
}

/// Opens a native Linux file/folder picker using `zenity` (GTK/portal) or `kdialog` (KDE fallback).
pub fn open_file_dialog(opts: &FileDialogOptions) -> Option<Vec<PathBuf>> {
    let mut cmd = Command::new("zenity");
    cmd.arg("--file-selection");
    if let Some(title) = &opts.title {
        cmd.arg("--title").arg(title);
    }
    if opts.directory {
        cmd.arg("--directory");
    }
    if opts.multiple {
        cmd.arg("--multiple").arg("--separator=\n");
    }
    if let Some(p) = &opts.default_path {
        cmd.arg(format!("--filename={}", p.display()));
    }
    for f in &opts.filters {
        cmd.arg(format!("--file-filter={f}"));
    }
    if let Ok(out) = cmd.output() {
        if out.status.success() {
            let paths = parse_dialog_paths(&String::from_utf8_lossy(&out.stdout));
            return if paths.is_empty() { None } else { Some(paths) };
        }
        if out.status.code() == Some(1) {
            return None; // User canceled
        }
    }

    // KDE Plasma fallback
    let mut kcmd = Command::new("kdialog");
    if opts.directory {
        kcmd.arg("--getexistingdirectory");
    } else {
        kcmd.arg("--getopenfilename");
    }
    if let Some(p) = &opts.default_path {
        kcmd.arg(p);
    } else {
        kcmd.arg(".");
    }
    if let Some(title) = &opts.title {
        kcmd.arg("--title").arg(title);
    }
    if let Ok(out) = kcmd.output() {
        if out.status.success() {
            let paths = parse_dialog_paths(&String::from_utf8_lossy(&out.stdout));
            return if paths.is_empty() { None } else { Some(paths) };
        }
    }
    None
}

/// Opens a native Linux save-file dialog using `zenity` or `kdialog`.
pub fn save_file_dialog(opts: &FileDialogOptions) -> Option<PathBuf> {
    let mut cmd = Command::new("zenity");
    cmd.args(["--file-selection", "--save", "--confirm-overwrite"]);
    if let Some(title) = &opts.title {
        cmd.arg("--title").arg(title);
    }
    if let Some(p) = &opts.default_path {
        cmd.arg(format!("--filename={}", p.display()));
    }
    if let Ok(out) = cmd.output() {
        if out.status.success() {
            return parse_dialog_paths(&String::from_utf8_lossy(&out.stdout))
                .into_iter()
                .next();
        }
        if out.status.code() == Some(1) {
            return None;
        }
    }

    let mut kcmd = Command::new("kdialog");
    kcmd.arg("--getsavefilename");
    if let Some(p) = &opts.default_path {
        kcmd.arg(p);
    } else {
        kcmd.arg(".");
    }
    if let Ok(out) = kcmd.output() {
        if out.status.success() {
            return parse_dialog_paths(&String::from_utf8_lossy(&out.stdout))
                .into_iter()
                .next();
        }
    }
    None
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn parses_portal_color_schemes() {
        assert_eq!(parse_portal_color_scheme("(<uint32 1>,)"), ColorScheme::Dark);
        assert_eq!(parse_portal_color_scheme("(<uint32 2>,)"), ColorScheme::Light);
        assert_eq!(parse_portal_color_scheme("(<uint32 0>,)"), ColorScheme::NoPreference);
    }

    #[test]
    fn parses_dialog_paths_multiline() {
        let out = "/home/user/a.txt\n\n/home/user/b.png\n";
        let paths = parse_dialog_paths(out);
        assert_eq!(paths, vec![PathBuf::from("/home/user/a.txt"), PathBuf::from("/home/user/b.png")]);
    }
}
