import json
import re
import sys
import shutil
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED

root = Path(__file__).resolve().parents[1]
lib = Path(sys.argv[1]).resolve()
pack = root / "resource_pack/JavaChatHud"
target = (root / "src/Target.hpp").read_text(encoding="utf-8")
[version] = re.findall(r'MinecraftVersion\[\] = "([0-9]+(?:\.[0-9]+){3})";', target)
manifest = dict(type="preload-native", name="JavaChat", author="sh-ayu",
                description="Java-style chat HUD and input bar. Bundles its UI resource pack.",
                version="0.2.2", minecraft_versions=[version], entry=lib.name,
                icon="icon.png", overwrite_files=["icon.png", "THIRD_PARTY_NOTICES.md"],
                overwrite_folders=["resources/minecraft_resource_packs/JavaChatHud"])


def bundle(name, entries):
    if not entries or not all(entries.values()):
        raise ValueError("Empty package or file")
    path = lib.parent / name
    with ZipFile(path, "w", ZIP_DEFLATED) as archive:
        for key, data in entries.items():
            if key.endswith(".json"):
                json.loads(data)
            archive.writestr(key, data)
    with ZipFile(path) as archive:
        if sorted(archive.namelist()) != sorted(entries) or archive.testzip() or any(archive.read(k) != v for k, v in entries.items()):
            raise ValueError(path)
    print(path)


elf = lib.read_bytes()
if elf[:6] != b"\x7fELF\x02\x01" or elf[18:20] != b"\xb7\x00":
    raise ValueError("Expected little-endian ARM64 ELF")
if version.encode() + b"\0" not in elf:
    raise ValueError("Minecraft version mismatch: rebuild the native library")
required = {"manifest.json", "ui/chat_screen.json", "ui/hud_screen.json",
            "textures/ui/jchat_send.png", "textures/ui/jchat_close.png"}
files = {p.relative_to(pack).as_posix(): p for p in pack.rglob("*") if p.is_file()}
if set(files) != required or any(p.is_symlink() or not p.resolve().is_relative_to(pack.resolve()) for p in files.values()):
    raise ValueError(f"Unexpected or missing UI files: {set(files) ^ required}")
ui = {key: p.read_bytes() for key, p in files.items()}
for key, data in ui.items():
    if key.endswith(".png") and not data.startswith(b"\x89PNG\r\n\x1a\n"):
        raise ValueError(key)
    if key.endswith(".json"):
        json.loads(data)
# The game exposes "command - description" as one collection value.
# JSON UI has prefix formatting but no split. Match the first separator,
# retaining the original label for arguments and longer server commands.
chat = json.loads(ui["ui/chat_screen.json"])
word = chat["jchat_word"]
word["bindings"][1]["source_property_name"] = "$token"
word["bindings"].append(dict(binding_type="view", source_property_name="$show", target_property_name="#visible"))
def plain(n):
    prefix = f"('%.{n}s' * #raw)"
    return f"(({prefix} - ' - ') = {prefix})"
for parent in ("auto_complete_panel_contents_with_item", "jchat_selected"):
    controls = chat[parent]["controls"]
    style = controls[1]["word@chat.jchat_word"]
    labels = [{f"word{n}@chat.jchat_word": {**style, "$token": f"('%.{n}s' * #raw)",
               "$show": f"({plain(n+1)} and (not {plain(n+2)}))"}} for n in range(1, 25)]
    labels.append({"other@chat.jchat_word": {**style, "$token": "(#raw)", "$show": plain(26)}})
    clean = "(#raw" + "".join(" - '\u00a7" + code + "'" for code in "r7faeb6c8") + ")"
    for label in labels:
        props = next(iter(label.values()))
        for key in ("$token", "$show"):
            props[key] = props[key].replace("#raw", clean)
    controls[1:2] = labels
ui["ui/chat_screen.json"] = json.dumps(chat).encode()
prefix = manifest["overwrite_folders"][0] + "/"
pack_entries = {prefix + k: v for k,v in ui.items()}
mod_entries = {"manifest.json": json.dumps(manifest).encode(), lib.name: elf,
               "icon.png": (root.parent / "assets/icon.png").read_bytes(),
               "THIRD_PARTY_NOTICES.md": (root / "THIRD_PARTY_NOTICES.md").read_bytes(),
               **pack_entries}
bundle("JavaChat.mcmod", mod_entries)
shutil.copyfile(lib.parent / "JavaChat.mcmod", lib.parent / "JavaChat.levipack")
bundle("JavaChatHud.mcpack", ui)
