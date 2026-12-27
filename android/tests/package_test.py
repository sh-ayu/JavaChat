from pathlib import Path
import tempfile, subprocess, sys, shutil, json, zipfile
root = Path(__file__).resolve().parents[1]
release = root/"build/android/arm64-v8a/release"
with tempfile.TemporaryDirectory() as folder:
    base = Path(folder)
    work = base/"android"
    (work/"src").mkdir(parents=True)
    shutil.copy(root/"src/Target.hpp",work/"src")
    shutil.copytree(root/"scripts",work/"scripts")
    shutil.copytree(root/"resource_pack",work/"resource_pack")
    shutil.copy(root/"THIRD_PARTY_NOTICES.md",work)
    (base/"assets").mkdir()
    shutil.copy(root.parent/"assets/icon.png",base/"assets")
    lib = work/"libJavaChat.so"
    shutil.copy(release/lib.name,lib)
    def run():
        return subprocess.run([sys.executable,work/"scripts/package.py",lib],capture_output=True)
    assert run().returncode == 0
    assert (work/"JavaChat.mcmod").read_bytes() == (work/"JavaChat.levipack").read_bytes()
    with zipfile.ZipFile(work/"JavaChat.mcmod") as z:
        assert z.read(lib.name) == lib.read_bytes()
        assert json.loads(z.read("manifest.json"))["minecraft_versions"] == ["1.26.71.1"]
    # The structure checks live in one place and run on the package built above.
    subprocess.run([sys.executable, root/"tests/mobile_ui_test.py", work/"JavaChat.mcmod"], check=True)
    target = work/"src/Target.hpp"
    original = target.read_bytes()
    target.write_bytes(original.replace(b"1.26.71.1", b"0.0.0.0"))
    assert b"Minecraft version mismatch" in run().stderr
    target.write_bytes(original)
    pack = work/"resource_pack/JavaChatHud"
    for file in list(pack.rglob("*")):
        if file.is_file():
            saved = file.read_bytes()
            file.unlink()
            assert b"missing UI files" in run().stderr
            file.write_bytes(saved)
    pack.rename(work/"missing")
    assert b"missing UI files" in run().stderr
    print("PASS package contents, 5 missing assets, missing pack")
