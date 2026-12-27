#!/usr/bin/env python3
"""Build libside_slide_prev_app.so and package a flashable module ZIP."""

import glob
import hashlib
import os
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent
SRC_DIR = ROOT / "src"
TEMPLATE_DIR = ROOT / "template"
BUILD_DIR = ROOT / "build"
DIST_DIR = ROOT / "dist"

SO_NAME = "libside_slide_prev_app.so"
PKG_PREFIX = "hyperos-side-slide-prev-app"


def read_module_version() -> str:
    prop_path = TEMPLATE_DIR / "module.prop"
    for line in prop_path.read_text(encoding="utf-8").splitlines():
        if line.startswith("version="):
            return line.split("=", 1)[1].strip()
    raise RuntimeError("version= not found in template/module.prop")


def find_ndk_clang(ndk_home: str) -> Path:
    pattern = os.path.join(
        ndk_home, "toolchains", "llvm", "prebuilt", "*", "bin", "aarch64-linux-android24-clang"
    )
    matches = sorted(glob.glob(pattern))
    if not matches:
        raise RuntimeError(f"aarch64-linux-android24-clang not found under {ndk_home}")
    return Path(matches[0])


def build_so() -> Path:
    BUILD_DIR.mkdir(parents=True, exist_ok=True)
    c_file = SRC_DIR / "side_slide_prev_app.c"
    so_out = BUILD_DIR / SO_NAME

    ndk_home = os.environ.get("ANDROID_NDK_HOME") or os.environ.get("ANDROID_NDK_ROOT")
    if ndk_home:
        cc = find_ndk_clang(ndk_home)
        cmd = [
            str(cc),
            "-shared",
            "-fPIC",
            "-O2",
            "-Wall",
            "-Wextra",
            "-Werror",
            "-fvisibility=hidden",
            "-Wl,-z,max-page-size=16384",
            "-Wl,-z,now",
            "-Wl,-z,relro",
            f"-Wl,-soname,{SO_NAME}",
            "-Wl,--no-undefined",
            "-Wl,--strip-all",
            str(c_file),
            "-llog",
            "-ldl",
            "-o",
            str(so_out),
        ]
        print("Building with Android NDK:", " ".join(cmd))
        subprocess.run(cmd, check=True)
        return so_out

    # Termux native build (explicit ld.lld link avoids Termux DT_RUNPATH injection)
    prefix = os.environ.get("PREFIX", "/data/data/com.termux/files/usr")
    clang = shutil.which("clang")
    lld = shutil.which("ld.lld")
    if not clang or not lld:
        raise RuntimeError("Set ANDROID_NDK_HOME or install clang and lld in Termux")

    rt_matches = sorted(
        glob.glob(os.path.join(prefix, "lib", "clang", "*", "lib", "linux", "libclang_rt.builtins-aarch64-android.a"))
    )
    if not rt_matches:
        raise RuntimeError(f"libclang_rt.builtins-aarch64-android.a not found under {prefix}/lib/clang")

    crtbegin = Path(prefix) / "lib" / "crtbegin_so.o"
    crtend = Path(prefix) / "lib" / "crtend_so.o"
    if not crtbegin.is_file() or not crtend.is_file():
        raise RuntimeError(f"NDK CRT objects missing under {prefix}/lib (install ndk-sysroot)")

    obj_out = BUILD_DIR / "side_slide_prev_app.o"
    compile_cmd = [
        clang,
        "--target=aarch64-linux-android24",
        "-fPIC",
        "-O2",
        "-Wall",
        "-Wextra",
        "-Werror",
        "-fvisibility=hidden",
        "-c",
        str(c_file),
        "-o",
        str(obj_out),
    ]
    link_cmd = [
        lld,
        "-EL",
        "--fix-cortex-a53-843419",
        "-z", "now",
        "-z", "relro",
        "-z", "max-page-size=16384",
        "--no-rosegment",
        "--hash-style=gnu",
        "--eh-frame-hdr",
        "-m", "aarch64linux",
        "-shared",
        "-soname", SO_NAME,
        "--no-undefined",
        "--strip-all",
        "-o", str(so_out),
        str(crtbegin),
        str(obj_out),
        f"-L{prefix}/lib",
        "-L/system/lib64",
        "-llog",
        "-ldl",
        "-lc",
        rt_matches[-1],
        str(crtend),
    ]
    print("Compiling (Termux):", " ".join(compile_cmd))
    subprocess.run(compile_cmd, check=True)
    print("Linking (Termux):", " ".join(link_cmd))
    subprocess.run(link_cmd, check=True)
    return so_out


def write_zip_entry(zf: zipfile.ZipFile, arcname: str, data: bytes, mode: int) -> None:
    zi = zipfile.ZipInfo(arcname)
    zi.compress_type = zipfile.ZIP_DEFLATED
    zi.create_system = 3  # Unix
    zi.external_attr = (mode & 0xFFFF) << 16
    zf.writestr(zi, data)


def package_zip(so_path: Path, version: str) -> Path:
    DIST_DIR.mkdir(parents=True, exist_ok=True)
    zip_path = DIST_DIR / f"{PKG_PREFIX}-{version}.zip"
    if zip_path.exists():
        zip_path.unlink()

    with zipfile.ZipFile(zip_path, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        for path in sorted(TEMPLATE_DIR.rglob("*")):
            if not path.is_file():
                continue
            rel = path.relative_to(TEMPLATE_DIR).as_posix()
            mode = 0o100755 if path.name in ("update-binary", "action.sh") else 0o100644
            write_zip_entry(zf, rel, path.read_bytes(), mode)

        write_zip_entry(zf, f"lib/arm64-v8a/{SO_NAME}", so_path.read_bytes(), 0o100644)

        for legal_rel in ("LICENSE", "THIRD_PARTY_NOTICES.md", "LICENSES/Apache-2.0.txt"):
            legal_path = ROOT / legal_rel
            if legal_path.is_file():
                write_zip_entry(zf, legal_rel, legal_path.read_bytes(), 0o100644)

    sha256 = hashlib.sha256(zip_path.read_bytes()).hexdigest()
    so_sha256 = hashlib.sha256(so_path.read_bytes()).hexdigest()
    sums_path = DIST_DIR / "SHA256SUMS.txt"
    sums_path.write_text(
        f"{sha256}  {zip_path.name}\n{so_sha256}  {SO_NAME}\n",
        encoding="utf-8",
    )
    print(f"Created {zip_path} ({zip_path.stat().st_size} bytes)")
    print(f"SHA256: {sha256}")
    return zip_path


def main() -> int:
    version = read_module_version()
    so_path = build_so()
    package_zip(so_path, version)
    return 0


if __name__ == "__main__":
    sys.exit(main())
