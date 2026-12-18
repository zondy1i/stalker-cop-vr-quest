"""Prepare the pinned upstream tree, then copy tracked Quest sources into it."""
from pathlib import Path
import argparse
import hashlib
import shutil
import subprocess
import zipfile

ROOT = Path(__file__).resolve().parents[1]
ENGINE = ROOT / ".work/engine"
BASE = "a38de55d4f684b1919b471e59ac842692beb76a2"
UPSTREAM = "https://github.com/CWR-Ports/xray-16-mobile.git"
SOURCES = ("src", "tests", "android", "res", "cmake", "Externals", "scripts")


def git(path, *args):
    return subprocess.check_output(["git", "-C", str(path), *args])


def checkout(target, remote, ref, local=None):
    if (target / ".git").is_dir():
        state = subprocess.run(["git", "-C", str(target), "rev-parse", "--verify", "HEAD"],
                               capture_output=True)
        if state.returncode == 0:
            if state.stdout.decode().strip() != ref:
                raise RuntimeError(f"Unexpected checkout in {target}")
            return
    target.mkdir(parents=True, exist_ok=True)
    if not (target / ".git").is_dir():
        if any(target.iterdir()):
            raise RuntimeError(f"Expected an empty build folder at {target}")
        git(target, "init", "-q")
    origin = local.resolve().as_uri() if local else remote
    git(target, "fetch", "--no-tags", "--depth=1", origin, ref)
    git(target, "-c", "core.autocrlf=false", "checkout", "--detach", ref)


def modules(parent, cache):
    for line in git(parent, "ls-tree", "-r", "HEAD").decode().splitlines():
        if not line.startswith("160000 "):
            continue
        meta, name = line.split("\t")
        remote = git(parent, "config", "-f", ".gitmodules", "--get",
                     f"submodule.{name}.url").decode().strip()
        sub = parent / name
        checkout(sub, remote, meta.split()[2], cache / name if cache else None)
        if sub.name == "xrLuaFix":
            modules(sub, cache / name if cache else None)
        patch = ROOT / "Externals" / (sub.name + ".patch")
        if patch.exists():
            if subprocess.run(["git", "-C", str(sub), "apply", "--reverse", "--check", str(patch)],
                              stderr=subprocess.DEVNULL).returncode:
                git(sub, "apply", "--whitespace=nowarn", str(patch))


def prepare(cache):
    checkout(ENGINE, UPSTREAM, BASE, cache)
    modules(ENGINE, cache)
    paths = git(ROOT, "ls-files", "-z", "--", *SOURCES).decode().split("\0")
    for name in paths:
        if not name or name.endswith(".patch"):
            continue
        path = ENGINE / name
        path.parent.mkdir(parents=True, exist_ok=True)
        if not path.exists() or path.read_bytes() != (ROOT / name).read_bytes():
            shutil.copyfile(ROOT / name, path)
    print("Quest source tree:", ENGINE)


def import_assets(apk):
    out = ENGINE / "android/app/src/main/assets"
    out.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(apk) as z:
        data = z.read("assets/copvr.zip")
        identifier = z.read("assets/copvr.id")
    if hashlib.sha256(data).hexdigest() != identifier.decode("ascii").split()[0]:
        raise ValueError("VR archive does not match the manifest")
    (out / "copvr.zip").write_bytes(data)
    (out / "copvr.id").write_bytes(identifier)
    print("VR assets imported into the local build folder")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--apk", type=Path, help="Local Quest release APK for the VR assets")
    parser.add_argument("--cache", type=Path, help="Optional local upstream checkout with submodules")
    args = parser.parse_args()
    prepare(args.cache)
    if args.apk:
        import_assets(args.apk)
