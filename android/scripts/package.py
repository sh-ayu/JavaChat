import json
import sys
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED

root = Path(__file__).resolve().parents[1]
lib = Path(sys.argv[1]).resolve()
pack = root / "resource_pack/JavaChatHud"
manifest = dict(type="preload-native", name="JavaChat", author="sh-ayu",
                description="Java-style chat HUD and input bar. Bundles its UI resource pack.",
                version="0.2.0", minecraft_versions=["1.26.70.x", "1.26.71.1"], entry=lib.name,
                icon="icon.png", overwrite_files=["icon.png"], overwrite_folders=[])


def bundle(name, entries):
    path = lib.parent / name
    with ZipFile(path, "w", ZIP_DEFLATED) as archive:
        for key, data in entries.items():
            if key.endswith(".json"):
                json.loads(data)
            archive.writestr(key, data)
    with ZipFile(path) as archive:
        if archive.testzip() or any(archive.read(k) != v for k, v in entries.items()):
            raise ValueError(path)
    print(path)


elf = lib.read_bytes()
if elf[:6] != b"\x7fELF\x02\x01" or elf[18:20] != b"\xb7\x00":
    raise ValueError("Expected little-endian ARM64 ELF")
pack_entries = {
    "resources/minecraft_resource_packs/JavaChatHud/" + p.relative_to(pack).as_posix(): p.read_bytes()
    for p in sorted(pack.rglob("*")) if p.is_file()
}
mod_entries = {"manifest.json": json.dumps(manifest).encode(), lib.name: elf,
               "icon.png": (root.parent / "assets/icon.png").read_bytes(),
               "THIRD_PARTY_NOTICES.md": (root / "THIRD_PARTY_NOTICES.md").read_bytes(),
               **pack_entries}
bundle("JavaChat.mcmod", mod_entries)
bundle("JavaChat.levipack", mod_entries)
bundle("JavaChatHud.mcpack", {
    p.relative_to(pack).as_posix(): p.read_bytes()
    for p in sorted(pack.rglob("*")) if p.is_file()
})
