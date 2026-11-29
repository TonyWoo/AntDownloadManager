#!/usr/bin/env python3
"""
AntGet Windows Release Packaging Script

Reads application brand & version metadata from res/app_brand.h (single source
of truth), optionally verifies PE zero-external-DLL imports, builds the
portable .zip package, compiles the Inno Setup 6 installer (.exe), and emits
SHA256SUMS.txt into the output directory.
"""

from __future__ import annotations

import argparse
import hashlib
import os
import re
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path

ROOT_DIR = Path(__file__).resolve().parent.parent
BRAND_HEADER = ROOT_DIR / "res" / "app_brand.h"
ISS_SCRIPT = Path(__file__).resolve().parent / "AntGet.iss"
README_FILE = ROOT_DIR / "README.md"

ALLOWED_SYSTEM_DLLS = {
    "advapi32.dll",
    "bcrypt.dll",
    "comctl32.dll",
    "comdlg32.dll",
    "gdi32.dll",
    "gdiplus.dll",
    "kernel32.dll",
    "msvcrt.dll",
    "ole32.dll",
    "shell32.dll",
    "shlwapi.dll",
    "user32.dll",
    "winhttp.dll",
    "ws2_32.dll",
}


def parse_brand_header(path: Path) -> dict[str, str]:
    text = path.read_text(encoding="utf-8")

    def extract_str(macro: str) -> str:
        m = re.search(rf'^\s*#define\s+{macro}\s+L?"([^"]+)"', text, re.MULTILINE)
        if not m:
            raise RuntimeError(f"Could not find macro {macro} in {path}")
        return m.group(1)

    app_name = extract_str("ANT_BRAND_EN_A")
    app_name_zh = extract_str("ANT_BRAND_ZH")
    app_version = extract_str("ANT_BRAND_VERSION_A")
    app_version_full = extract_str("ANT_BRAND_VERSION_FULL_A")
    app_exe = extract_str("ANT_BRAND_EXE_A")
    cli_exe = extract_str("ANT_BRAND_CLI_EXE_A")

    # ANT_BRAND_DATA_DIR may reference ANT_BRAND_EN
    m_dir = re.search(r'^\s*#define\s+ANT_BRAND_DATA_DIR\s+(.+)$', text, re.MULTILINE)
    if m_dir and '"' in m_dir.group(1):
        data_dir = re.search(r'"([^"]+)"', m_dir.group(1)).group(1)
    else:
        data_dir = app_name

    # ANT_BRAND_MUTEX is composed from L"Local\\" ANT_BRAND_EN L"_SingleInstance_Mutex"
    mutex = f"Local\\{app_name}_SingleInstance_Mutex"

    return {
        "AppName": app_name,
        "AppNameZh": app_name_zh,
        "AppVersion": app_version,
        "AppVersionFull": app_version_full,
        "AppExeName": app_exe,
        "CliExeName": cli_exe,
        "AppDataDir": data_dir,
        "AppMutex": mutex,
    }


def normalize_four_part_version(version: str) -> str:
    """Convert a version string like '1.3' or '1.3.2-rc1' to numeric 'a.b.c.d'."""
    core = version.lstrip("vV").split("-", 1)[0].split("+", 1)[0]
    parts = [p for p in core.split(".") if p.isdigit()]
    nums = [int(p) for p in parts[:4]]
    while len(nums) < 4:
        nums.append(0)
    return ".".join(str(n) for n in nums)


def find_objdump() -> str | None:
    found = shutil.which("objdump")
    if found:
        return found
    candidates = [
        Path(r"C:\msys64\mingw64\bin\objdump.exe"),
        Path(r"C:\msys64\ucrt64\bin\objdump.exe"),
    ]
    for c in candidates:
        if c.is_file():
            return str(c)
    return None


def verify_zero_third_party_imports(exe_path: Path) -> None:
    objdump = find_objdump()
    if not objdump:
        raise RuntimeError("objdump not found; cannot verify PE DLL imports")
    proc = subprocess.run(
        [objdump, "-p", str(exe_path)],
        capture_output=True,
        text=True,
        check=True,
    )
    dlls = sorted(
        {m.group(1).strip() for m in re.finditer(r"DLL Name:\s*(\S+)", proc.stdout)}
    )
    if not dlls:
        raise RuntimeError(f"Failed to parse any DLL imports from {exe_path}")
    disallowed = [d for d in dlls if d.lower() not in ALLOWED_SYSTEM_DLLS]
    print(f"[check] PE imports ({len(dlls)}): {', '.join(dlls)}")
    if disallowed:
        raise RuntimeError(
            f"Unexpected third-party DLL imports detected: {', '.join(disallowed)}"
        )


def find_iscc(explicit_path: str | None) -> str:
    if explicit_path:
        p = Path(explicit_path)
        if not p.is_file():
            raise FileNotFoundError(f"Specified ISCC not found: {explicit_path}")
        return str(p)

    for name in ("iscc", "ISCC.exe"):
        found = shutil.which(name)
        if found:
            return found

    candidates = [
        Path(r"C:\Program Files (x86)\Inno Setup 6\ISCC.exe"),
        Path(r"C:\Program Files\Inno Setup 6\ISCC.exe"),
        Path(r"C:\ProgramData\Chocolatey\bin\iscc.exe"),
        Path(os.environ.get("LOCALAPPDATA", "")) / "Programs" / "Inno Setup 6" / "ISCC.exe",
    ]
    for c in candidates:
        if c.is_file():
            return str(c)

    raise FileNotFoundError(
        "Inno Setup 6 compiler (ISCC.exe) not found. "
        "Install via 'winget install JRSoftware.InnoSetup' or pass --iscc <path>."
    )


def build_portable_zip(
    exe_path: Path, exe_name: str, cli_path: Path, cli_name: str, out_zip: Path
) -> None:
    out_zip.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(out_zip, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as zf:
        zf.write(exe_path, arcname=exe_name)
        zf.write(cli_path, arcname=cli_name)
        if README_FILE.is_file():
            zf.write(README_FILE, arcname="README.md")
    print(f"[ok] Portable archive created: {out_zip} ({out_zip.stat().st_size:,} bytes)")


def build_installer(
    iscc_path: str,
    brand: dict[str, str],
    version: str,
    version_full: str,
    exe_path: Path,
    cli_path: Path,
    out_dir: Path,
    base_name: str,
) -> Path:
    out_dir.mkdir(parents=True, exist_ok=True)
    defines = {
        "AppName": brand["AppName"],
        "AppNameZh": brand["AppNameZh"],
        "AppVersion": version,
        "AppVersionFull": version_full,
        "AppExeName": brand["AppExeName"],
        "CliExeName": brand["CliExeName"],
        "AppDataDir": brand["AppDataDir"],
        "AppMutex": brand["AppMutex"],
        "AppPublisher": brand["AppName"],
        "SourceExe": str(exe_path.resolve()),
        "SourceCliExe": str(cli_path.resolve()),
        "ReadmeFile": str(README_FILE.resolve()),
        "OutputDir": str(out_dir.resolve()),
        "OutputBaseFilename": base_name,
    }
    cmd = [iscc_path]
    for k, v in defines.items():
        cmd.append(f"/D{k}={v}")
    cmd.append(str(ISS_SCRIPT))

    print(f"[build] Running Inno Setup compiler: {iscc_path}")
    subprocess.run(cmd, check=True)

    out_exe = out_dir / f"{base_name}.exe"
    if not out_exe.is_file():
        raise RuntimeError(f"Expected installer not found after ISCC: {out_exe}")
    print(f"[ok] Windows installer created: {out_exe} ({out_exe.stat().st_size:,} bytes)")
    return out_exe


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def write_checksums(files: list[Path], out_path: Path) -> None:
    lines = []
    for p in sorted(files, key=lambda x: x.name):
        digest = sha256_file(p)
        lines.append(f"{digest}  {p.name}")
    out_path.write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"[ok] Checksums written: {out_path}")
    for line in lines:
        print(f"     {line}")


def main() -> int:
    parser = argparse.ArgumentParser(description="Package AntGet Windows installer & portable zip.")
    parser.add_argument("--version", help="Override package version (e.g. from git tag v1.3.0 -> 1.3.0)")
    parser.add_argument("--exe", default=str(ROOT_DIR / "build" / "AntGet.exe"), help="Path to built AntGet.exe")
    parser.add_argument("--cli-exe", default=str(ROOT_DIR / "build" / "antget-cli.exe"), help="Path to built antget-cli.exe")
    parser.add_argument("--out-dir", default=str(ROOT_DIR / "dist"), help="Output directory (default: dist)")
    parser.add_argument("--iscc", default=None, help="Explicit path to Inno Setup ISCC.exe")
    parser.add_argument("--portable-only", action="store_true", help="Skip Inno Setup build and only emit portable zip")
    parser.add_argument("--check-imports", action="store_true", help="Verify PE imports contain only Windows system DLLs")
    args = parser.parse_args()

    brand = parse_brand_header(BRAND_HEADER)
    version = args.version.lstrip("vV") if args.version else brand["AppVersion"]
    version_full = normalize_four_part_version(version) if args.version else brand["AppVersionFull"]

    if args.version and not version.startswith(brand["AppVersion"]):
        print(
            f"[warn] Override version '{version}' differs from res/app_brand.h "
            f"ANT_BRAND_VERSION_A='{brand['AppVersion']}'. Consider syncing res/app_brand.h before release.",
            file=sys.stderr,
        )

    exe_path = Path(args.exe)
    if not exe_path.is_file():
        print(f"[error] Executable not found: {exe_path}. Build it first (e.g. build.bat or make).", file=sys.stderr)
        return 1

    cli_path = Path(args.cli_exe)
    if not cli_path.is_file():
        print(f"[error] CLI executable not found: {cli_path}. Build it first (e.g. build.bat or make).", file=sys.stderr)
        return 1

    if args.check_imports:
        verify_zero_third_party_imports(exe_path)
        verify_zero_third_party_imports(cli_path)

    out_dir = Path(args.out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)

    app_name = brand["AppName"]
    artifacts: list[Path] = []

    standalone_exe = out_dir / brand["AppExeName"]
    shutil.copy2(exe_path, standalone_exe)
    print(f"[ok] Standalone executable copied: {standalone_exe} ({standalone_exe.stat().st_size:,} bytes)")
    artifacts.append(standalone_exe)

    standalone_cli = out_dir / brand["CliExeName"]
    shutil.copy2(cli_path, standalone_cli)
    print(f"[ok] Standalone CLI copied: {standalone_cli} ({standalone_cli.stat().st_size:,} bytes)")
    artifacts.append(standalone_cli)

    portable_zip = out_dir / f"{app_name}-{version}-win64-portable.zip"
    build_portable_zip(exe_path, brand["AppExeName"], cli_path, brand["CliExeName"], portable_zip)
    artifacts.append(portable_zip)

    if not args.portable_only:
        iscc_path = find_iscc(args.iscc)
        setup_base = f"{app_name}-{version}-win64-setup"
        setup_exe = build_installer(
            iscc_path, brand, version, version_full, exe_path, cli_path, out_dir, setup_base
        )
        artifacts.append(setup_exe)

    write_checksums(artifacts, out_dir / "SHA256SUMS.txt")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
