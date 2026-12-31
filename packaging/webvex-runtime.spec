Name:           webvex-runtime
Version:        0.0.2
Release:        1%{?dist}
Summary:        Shared Evergreen Chromium WebView runtime for Linux
License:        MIT OR Apache-2.0
URL:            https://github.com/HemantKArya/WebVex

Requires:       glibc >= 2.35, nss, mesa-libgbm, alsa-lib, atk, cups-libs, libdrm, libxkbcommon

%description
WebVex provides a WebView2-style shared Evergreen Chromium runtime on Linux
so desktop and Tauri v2 apps stay ~0.5 MB instead of bundling Electron.

%install
mkdir -p %{buildroot}/opt/webvex/runtime/%{version}
mkdir -p %{buildroot}/usr/bin
mkdir -p %{buildroot}/usr/include
cp -a runtime/installed/* %{buildroot}/opt/webvex/runtime/%{version}/
ln -sfn /opt/webvex/runtime/%{version} %{buildroot}/opt/webvex/runtime/current
cp -f target/release/webvex %{buildroot}/usr/bin/webvex
cp -f include/webvex.h include/webvex_gtk.h %{buildroot}/usr/include/

%files
/opt/webvex/runtime/%{version}
/opt/webvex/runtime/current
/usr/bin/webvex
/usr/include/webvex.h
/usr/include/webvex_gtk.h
