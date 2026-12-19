"""Run after prepare.py with ANDROID_HOME and ANDROID_NDK_HOME set on Windows.

python tests/quest_water/run.py path/to/OpenXRay.apk
Omit the APK to test the source overrides against the prepared engine.
Uses a temporary ADB directory and an EGL pbuffer, without installing an app.
"""
import argparse
import io
import os
from pathlib import Path
import re
import subprocess
import tempfile
import uuid
import zipfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
ENGINE = ROOT if (ROOT / "src/Layers/xrRenderPC_GL/rgl_essl_web.h").exists() else ROOT / ".work/engine"


def shader_inputs(work, read):
    def expand(name):
        text = read("gamedata/shaders/gl/" + name.replace("\\", "/")).decode("latin1")
        return re.sub(r'#include\s+"([^"]+)"', lambda m: expand(m[1]), text) + "\n"

    common = "#version 300 es\n#define SUN_QUALITY 2\n#define SMAP_size 1536\n#define GBUFFER_OPTIMIZATION 1\n"
    for shader in ("water", "waterd"):
        for ext in (".vs", ".ps"):
            for mode in ("on", "off", "plain"):
                prefix = common if mode == "off" else common + "#define USE_SOFT_WATER 1\n"
                src = shader + ("" if mode == "plain" else "_soft") + ext
                dest = ("" if mode == "plain" else mode + "_") + shader + ext
                (work / dest).write_bytes((prefix + expand(src)).encode("latin1"))


def source(name):
    override = ROOT / "res" / name
    # Upstream checkouts on Windows may have CRLF. The Quest overlay uses LF.
    # When testing an APK we always use the exact bytes from the archive.
    return (override if override.exists() else ENGINE / "res" / name).read_bytes().replace(b"\r\n", b"\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("apk", type=Path, nargs="?")
    args = parser.parse_args()
    adb = Path(os.environ["ANDROID_HOME"]) / "platform-tools/adb.exe"
    clang = Path(os.environ["ANDROID_NDK_HOME"]) / "toolchains/llvm/prebuilt/windows-x86_64/bin/clang++.exe"
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        if args.apk:
            with zipfile.ZipFile(args.apk) as apk, zipfile.ZipFile(io.BytesIO(apk.read("assets/copvr.zip"))) as z:
                shader_inputs(work, z.read)
        else:
            shader_inputs(work, source)
        subprocess.run([clang, "--target=aarch64-linux-android26", "-static-libstdc++", "-std=c++17", "-O2",
                        "-I", ROOT / "src", "-I", ENGINE / "src", HERE / "probe.cpp",
                        "-lEGL", "-lGLESv3", "-o", work / "probe"], check=True)

        remote = "/data/local/tmp/copvr-water-" + uuid.uuid4().hex
        paths = list(work.iterdir())
        subprocess.run([adb, "shell", "mkdir", remote], check=True)
        try:
            subprocess.run([adb, "push", *paths, remote + "/"], check=True, stdout=subprocess.DEVNULL)
            result = subprocess.run([adb, "shell", f"cd {remote} && chmod 700 probe && ./probe"])
        finally:
            subprocess.run([adb, "shell", "rm", "-f", *[remote + "/" + p.name for p in paths]], check=True)
            subprocess.run([adb, "shell", "rmdir", remote], check=True)
        raise SystemExit(result.returncode)


if __name__ == "__main__":
    main()
