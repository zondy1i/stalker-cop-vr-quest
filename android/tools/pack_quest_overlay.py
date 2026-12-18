"""Rebuild the APK assets from a clean VR overlay directory containing gamedata/."""
from pathlib import Path
import hashlib
import sys
import zipfile

src = Path(sys.argv[1]).resolve() / "gamedata"
out = Path(__file__).resolve().parents[1] / "app/src/main/assets"
out.mkdir(parents=True, exist_ok=True)
archive = out / "copvr.zip"
kinds = {"configs", "meshes", "scripts", "shaders", "sounds", "textures"}
extensions = {".ltx", ".xml", ".ogf", ".ogg", ".script", ".s", ".ps", ".vs", ".h", ".dds", ".thm"}
required = ["configs/copvr_rig.ltx", "shaders/gl/copvr_watch.s", "shaders/gl/copvr_bandage.s",
            "configs/copvr_equipment.ltx", "shaders/gl/combine_2_naa.ps"]
if not all((src / f).is_file() for f in required):
    raise SystemExit("Missing required Quest overlay files")
total = count = 0
with zipfile.ZipFile(archive.with_suffix(".tmp"), "w", zipfile.ZIP_DEFLATED) as z:
    for path in sorted(src.rglob("*")):
        rel = path.relative_to(src)
        if not path.is_file() or rel.parts[0] not in kinds or path.is_symlink():
            continue
        if path.suffix not in extensions and path.name != ".s":
            continue
        data = path.read_bytes()
        entry = zipfile.ZipInfo("gamedata/" + rel.as_posix())
        z.writestr(entry, data, compress_type=zipfile.ZIP_DEFLATED, compresslevel=6)
        total += len(data)
        count += 1
with zipfile.ZipFile(archive.with_suffix(".tmp")) as z:
    if z.testzip() is not None:
        raise IOError("Corrupt VR archive")
archive.with_suffix(".tmp").replace(archive)
digest = hashlib.sha256(archive.read_bytes()).hexdigest()
(out / "copvr.id").write_bytes(f"{digest} {count} {total}".encode("ascii"))
print(digest, count, total, archive.stat().st_size)
