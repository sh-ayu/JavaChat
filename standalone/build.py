import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
from zipfile import ZipFile, ZIP_DEFLATED

base = Path(__file__).resolve().parent
root = base.parent
out = root / "build" / "standalone"
out.mkdir(parents=True, exist_ok=True)
os.chdir(out)
dll = out / "JavaChatStandalone.dll"
mh_root = root / "third_party" / "minhook"


def run(*args):
    subprocess.run(args, check=True)


def build_c_obj(src: Path) -> Path:
    obj = out / (src.stem + ".obj")
    run("clang-cl", "/c", "/O2", "/MT", "/utf-8", "/DNOMINMAX",
        "/I" + str(mh_root / "include"), "/I" + str(mh_root / "src"),
        str(src), "/Fo:" + str(obj))
    return obj


def build(name, *files):
    run("clang-cl", "/std:c++20", "/EHsc", "/O2", "/MT", "/utf-8", "/DNOMINMAX",
        "/W4", "/I" + str(root / "src"), "/I" + str(mh_root / "include"),
        *files, "/Fe:" + str(name))


mh_objs = [
    build_c_obj(mh_root / "src" / "buffer.c"),
    build_c_obj(mh_root / "src" / "hook.c"),
    build_c_obj(mh_root / "src" / "trampoline.c"),
    build_c_obj(mh_root / "src" / "hde" / "hde64.c"),
]

build(
    dll, "/LD",
    base / "Loader.cpp",
    base / "Layout.cpp",
    base / "NativeHooks.cpp",
    root / "src/core/ChatConfig.cpp",
    root / "src/core/ChatFormatter.cpp",
    root / "src/core/ChatHistory.cpp",
    *mh_objs,
    "version.lib",
)

imports = subprocess.check_output(["llvm-readobj", "--coff-imports", dll], text=True)
deps = [x.split(": ", 1)[1].lower() for x in imports.splitlines() if "Name: " in x]
print("DLL imports", deps, flush=True)
assert deps and set(deps) <= {"version.dll", "kernel32.dll", "user32.dll", "advapi32.dll"}

build("core_tests.exe", root / "tests/test_javachat.cpp", *sorted((root / "src/core").glob("*.cpp")))
run(out / "core_tests.exe")

with tempfile.TemporaryDirectory(dir=out, prefix="模擬環境-") as tmp:
    game = Path(tmp)
    mod = game / "mods/JavaChatStandalone"
    mod.mkdir(parents=True)
    shared = game / "Minecraft Bedrock/Users/Shared/games/com.mojang"
    pack = shared / "resource_packs/JavaChatStandalone"
    cfg = mod / "standalone.json"
    log = mod / "standalone.log"
    shutil.copyfile(dll, mod / dll.name)
    exe = game / "Minecraft.Windows.exe"
    (game / "host.cpp").write_text(r'''
#include <windows.h>
int main() {
    if (!LoadLibraryW(L"mods/JavaChatStandalone/JavaChatStandalone.dll")) return 1;
    for (int i=0;i<500;i++) {
        if (GetFileAttributesW(L"mods/JavaChatStandalone/standalone.log")!=INVALID_FILE_ATTRIBUTES) {
            Sleep(50);
            return 0;
        }
        Sleep(10);
    }
    return 2;
}
''')

    def host(version):
        rc = game / "host.rc"
        rc.write_text(f"1 VERSIONINFO\nFILEVERSION {version}\nBEGIN\nEND\n")
        run("llvm-rc", "/fo", game / "host.res", rc)
        build(exe, game / "host.cpp", game / "host.res")

    def check(expected):
        log.unlink(missing_ok=True)
        subprocess.run([exe], cwd=game, check=True, timeout=10)
        txt = log.read_text()
        assert txt.startswith(expected), txt
        print("PASS", expected, "->", txt.strip())

    def verify_keyboard(ui):
        screen = ui["chat_screen"]
        assert screen["$screen_content"] == "chat.jc_keyboard_content"
        assert screen["variables"][0]["$screen_content"] == "chat.chat_screen_content"
        box = ui["jc_text_edit_box@common.text_edit_box"]
        assert box["$font_type"] == "default"
        mappings = {(m.get("from_button_id"), m.get("to_button_id")) for m in box["button_mappings"]}
        assert ("button.menu_autocomplete", "button.chat_autocomplete") in mappings
        assert ("button.menu_autocomplete_back", "button.chat_autocomplete_back") in mappings
        assert ("button.menu_textedit_up", "button.chat_previous_message") in mappings
        assert ("button.menu_textedit_down", "button.chat_next_message") in mappings
        kb = ui["jc_keyboard_content"]
        kb_maps = {(m.get("from_button_id"), m.get("to_button_id")) for m in kb["button_mappings"]}
        assert ("button.menu_cancel", "button.chat_menu_cancel") in kb_maps
        controls = {key: value for item in kb["controls"] for key, value in item.items()}
        assert not any("chat_header" in key or "chat_top_panel" in key for key in controls)
        bar = controls["chat_bottom_panel"]
        assert bar["size"] == ["100% - 4px", 12] and bar["offset"] == [2, -2]
        assert controls["autocomplete_commands_panel@chat.commands_panel"]["offset"][1] <= -14

    host("1,26,70,1")
    check("Unsupported")
    host("1,26,60,5")
    check("Missing isolated")
    shared.mkdir(parents=True)
    user_mcpe = game / "Minecraft Bedrock/Users/12345/games/com.mojang/minecraftpe"
    user_mcpe.mkdir(parents=True)
    grp = user_mcpe / "global_resource_packs.json"
    grp.write_text('[{"pack_id":"11111111-1111-1111-1111-111111111111","version":[1,0,0]}]')
    (game / "PreLoader.dll").touch()
    check("External")
    (game / "PreLoader.dll").unlink()
    assert not pack.exists()
    check("Ready")
    grp_data = json.loads(grp.read_text())
    assert grp_data[0]["pack_id"] == "caa83a1f-a899-4a9f-9ce5-8aac631106ba" and grp_data[0]["version"] == [0, 1, 0]
    assert grp_data[1]["pack_id"] == "11111111-1111-1111-1111-111111111111"

    def read_ui(name):
        return json.loads((pack / f"ui/{name}_screen.json").read_text())

    assert read_ui("hud")["chat_panel/stack_panel"]["visible"] is False
    assert read_ui("hud")["chat_grid_item"]["visible"] is False
    assert json.loads((pack / "manifest.json").read_text())["modules"][0]["type"] == "resources"
    verify_keyboard(read_ui("chat"))

    host("1,26,70,3")
    check("Ready")
    verify_keyboard(read_ui("chat"))
    for name in ("hud", "chat"):
        shutil.copyfile(pack / f"ui/{name}_screen.json", out / f"{name}_screen.json")

    cfg.write_text('{"width": 275, "fadeDelaySec": 3.5, "backgroundOpacity": 0.75}')
    check("Ready")
    assert abs(read_ui("chat")["jc_input_bg"]["alpha"] - 0.75) < 1e-3

    cfg.write_text('{')
    check("Invalid")
    assert abs(read_ui("chat")["jc_input_bg"]["alpha"] - 0.75) < 1e-3

    cfg.write_text('{"enabled":false}')
    check("Disabled")
    for name in ("hud", "chat"):
        assert read_ui(name) == {"namespace": name}
    grp_after = json.loads(grp.read_text())
    assert len(grp_after) == 1 and grp_after[0]["pack_id"] == "11111111-1111-1111-1111-111111111111"

    (pack / "manifest.json").write_text("{}")
    check("Existing unrelated")
    assert (pack / "manifest.json").read_text() == "{}"

manifest = dict(
    type="preload-native",
    name="JavaChatStandalone",
    entry=dll.name,
    version="0.2.0",
    author="sh-ayu",
    minecraft_versions=["1.26.60.5", "1.26.70.3"],
    description="Native-hooked Java-style chat HUD and input bar for Windows without LeviLamina.",
)
archive = dll.with_suffix(".mcmod")
with ZipFile(archive, "w", ZIP_DEFLATED) as z:
    z.writestr("manifest.json", json.dumps(manifest))
    z.write(dll, dll.name)
with ZipFile(archive) as z:
    assert z.testzip() is None and z.read(json.loads(z.read("manifest.json"))["entry"]) == dll.read_bytes()
print("PASS mcmod")
