"""Install the pinned Khronos Android loader and headers for the local build."""
import hashlib
from io import BytesIO
from pathlib import Path
import sys
import urllib.request
import zipfile

VERSION = "1.1.65"
SHA256 = "a298c326085b09181c85235fb04d37510939bd30938ed4322c093c09780e8643"
URL = ("https://repo.maven.apache.org/maven2/org/khronos/openxr/"
       f"openxr_loader_for_android/{VERSION}/openxr_loader_for_android-{VERSION}.aar")
PREFIX = Path(__file__).resolve().parents[1] / ".work/engine/android-deps/arm64-v8a"


def install(name, data):
    path = PREFIX / name
    path.parent.mkdir(parents=True, exist_ok=True)
    if not path.exists() or path.read_bytes() != data:
        path.write_bytes(data)


if __name__ == "__main__":
    if len(sys.argv) == 2:
        data = Path(sys.argv[1]).read_bytes()
    else:
        with urllib.request.urlopen(URL, timeout=60) as response:
            data = response.read()
    if hashlib.sha256(data).hexdigest() != SHA256:
        raise SystemExit("OpenXR loader archive failed SHA-256 verification")
    with zipfile.ZipFile(BytesIO(data)) as archive:
        install("lib/libopenxr_loader.so", archive.read("jni/arm64-v8a/libopenxr_loader.so"))
        for entry in archive.namelist():
            if entry.startswith("prefab/modules/headers/include/openxr/") and entry.endswith(".h"):
                install("include/openxr/" + Path(entry).name, archive.read(entry))
    print("Installed OpenXR", VERSION, "in", PREFIX)
