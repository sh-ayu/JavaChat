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


def run(*args):
    subprocess.run(args, check=True)


def build(name, *files):
    run("clang-cl", "/std:c++20", "/EHsc", "/O2", "/MT", "/utf-8", "/DNOMINMAX",
        "/W4", "/I" + str(root / "src"), *files, "/Fe:" + str(name))


build(dll, "/LD", base/"Loader.cpp", base/"Layout.cpp", root/"src/core/ChatConfig.cpp", "version.lib")
imports = subprocess.check_output(["llvm-readobj","--coff-imports",dll], text=True)
deps = [x.split(": ",1)[1].lower() for x in imports.splitlines() if "Name: " in x]
print("DLL imports",deps,flush=True)
assert deps and set(deps) <= {"version.dll","kernel32.dll","user32.dll","advapi32.dll"}
build("core_tests.exe",root/"tests/test_javachat.cpp",*sorted((root/"src/core").glob("*.cpp")))
run(out/"core_tests.exe")

with tempfile.TemporaryDirectory(dir=out, prefix="模擬環境-") as tmp:
    game = Path(tmp)
    mod = game/"mods/JavaChatStandalone"
    mod.mkdir(parents=True)
    shared = game/"Minecraft Bedrock/Users/Shared/games/com.mojang"
    pack = shared/"resource_packs/JavaChatStandalone"
    cfg = mod/"standalone.json"
    log = mod/"standalone.log"
    shutil.copyfile(dll,mod/dll.name)
    exe = game/"Minecraft.Windows.exe"
    (game/"host.cpp").write_text(r'''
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
        rc = game/"host.rc"
        rc.write_text(f"1 VERSIONINFO\nFILEVERSION {version}\nBEGIN\nEND\n")
        run("llvm-rc","/fo",game/"host.res",rc)
        build(exe,game/"host.cpp",game/"host.res")

    def check(expected):
        log.unlink(missing_ok=True)
        subprocess.run([exe],cwd=game,check=True,timeout=10)
        assert log.read_text().startswith(expected),log.read_text()
        print("PASS",expected)

    def verify_keyboard(ui):
        screen = ui["chat_screen"]
        assert screen["$screen_content"] == "chat.jc_keyboard_content"
        assert screen["variables"][0]["$screen_content"] == "chat.chat_screen_content"
        controls = {key: value for item in ui["jc_keyboard_content"]["controls"] for key,value in item.items()}
        assert not any("chat_header" in key or "chat_top_panel" in key for key in controls)
        bar = controls["chat_bottom_panel"]
        assert bar["size"] == ["100% - 4px", 12] and bar["offset"] == [2,-2]
        assert len(bar["controls"]) == 1
        box = bar["controls"][0]["text_box@chat.text_edit_box"]
        assert box["$text_background_default"] == box["$text_background_hover"] == "chat.jc_input_bg"
        assert controls["autocomplete_commands_panel@chat.commands_panel"]["offset"][1] <= -14
        assert controls["messages_panel@chat.messages_scrolling_panel"]["offset"][1] <= -14
        return controls["messages_panel@chat.messages_scrolling_panel"]

    host("1,26,70,1")
    check("Unsupported")
    host("1,26,60,5")
    check("Missing isolated")
    shared.mkdir(parents=True)
    (game/"PreLoader.dll").touch()
    check("External")
    (game/"PreLoader.dll").unlink()
    assert not pack.exists()
    check("Ready")
    def read_ui(name):
        return json.loads((pack/f"ui/{name}_screen.json").read_text())
    assert read_ui("hud")["anim_chat_bg_wait"]["duration"]==9
    assert read_ui("chat")["chat_background"]["alpha"]==0
    assert json.loads((pack/"manifest.json").read_text())["modules"][0]["type"]=="resources"
    assert verify_keyboard(read_ui("chat"))["size"][0] == 320
    host("1,26,70,3")
    check("Ready")
    assert verify_keyboard(read_ui("chat"))["size"][0] == 320
    for name in ("hud","chat"):
        shutil.copyfile(pack/f"ui/{name}_screen.json",out/f"{name}_screen.json")
    cfg.write_text('{"width": 275, "fadeDelaySec": 3.5, "fontScale": 100}')
    check("Ready")
    assert read_ui("hud")["anim_chat_txt_wait"]["duration"]==3.5
    assert read_ui("hud")["chat_grid_item/chat_background/chat_text"]["font_scale_factor"]==2
    assert verify_keyboard(read_ui("chat"))["size"][0]==275
    cfg.write_text('{')
    check("Invalid")
    assert read_ui("hud")["anim_chat_txt_wait"]["duration"]==3.5
    cfg.write_text('{"enabled":false}')
    check("Disabled")
    for name in ("hud","chat"):
        assert read_ui(name)=={"namespace":name}
    (pack/"manifest.json").write_text("{}")
    check("Existing unrelated")
    assert (pack/"manifest.json").read_text()=="{}"

manifest = dict(type="preload-native",name="JavaChatStandalone",entry=dll.name,
                version="0.1.1",author="sh-ayu",minecraft_versions=["1.26.60.5","1.26.70.3"],
                description="Java-style chat UI for isolated Windows instances. Activate JavaChat Standalone in Global Resources.")
archive = dll.with_suffix(".mcmod")
with ZipFile(archive,"w",ZIP_DEFLATED) as z:
    z.writestr("manifest.json",json.dumps(manifest))
    z.write(dll,dll.name)
with ZipFile(archive) as z:
    assert z.testzip() is None and z.read(json.loads(z.read("manifest.json"))["entry"])==dll.read_bytes()
print("PASS mcmod")
