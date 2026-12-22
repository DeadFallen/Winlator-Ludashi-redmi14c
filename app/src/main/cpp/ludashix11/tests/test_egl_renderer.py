#!/usr/bin/env python3
"""Exercise the production EGL compositor with Mesa software rendering.

Uses Android NDK Khronos headers when ANDROID_NDK_HOME (or an explicit path)
is supplied; otherwise uses the host Khronos development headers.
"""
import os
import pathlib
import subprocess
import sys
import tempfile

root = pathlib.Path(__file__).resolve().parents[1]
ndk_arg = sys.argv[1] if len(sys.argv) > 1 else os.environ.get("ANDROID_NDK_HOME")
if ndk_arg:
    headers = pathlib.Path(ndk_arg) / "toolchains/llvm/prebuilt/linux-x86_64/sysroot/usr/include"
else:
    headers = pathlib.Path("/usr/include")
missing = [name for name in ("EGL", "GLES2", "GLES3", "KHR") if not (headers / name).is_dir()]
if missing:
    raise SystemExit(
        f"Missing Khronos headers under {headers}: {', '.join(missing)}. "
        "Install EGL/GLES development headers or provide ANDROID_NDK_HOME."
    )

with tempfile.TemporaryDirectory(prefix="ludashi-egl-") as directory:
    folder = pathlib.Path(directory)
    for name in ("EGL", "GLES2", "GLES3", "KHR"):
        (folder / name).symlink_to(headers / name, target_is_directory=True)
    binary = folder / "test"
    subprocess.run([
        "g++", "-std=c++20", "-O1", "-g", "-DFMT_HEADER_ONLY=1",
        "-DEGL_NO_PLATFORM_SPECIFIC_TYPES",
        "-include", str(root / "include/common.h"), "-I" + str(folder),
        *["-I" + str(root / p) for p in
          ("tests/egl_stubs", "tests/stubs", ".", "include", "third_party")],
        str(root / "tests/test_egl_renderer.cpp"),
        str(root / "src/native_egl_renderer.cpp"),
        str(root / "src/native_drawable.cpp"),
        "-l:libEGL.so.1", "-l:libGL.so.1", "-ldl", "-pthread",
        "-o", str(binary),
    ], check=True)
    subprocess.run(
        [str(binary)],
        env={**os.environ, "EGL_PLATFORM": "surfaceless", "LIBGL_ALWAYS_SOFTWARE": "1"},
        check=True,
    )
