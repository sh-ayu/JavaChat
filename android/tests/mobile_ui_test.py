"""Check the chat screen inside a built package: python mobile_ui_test.py [package]

These checks cover structure and expressions only. Whether candidates appear, insert and
keep the keyboard is decided by a device run, never by this file (0.2.3 to 0.2.6 passed
an earlier version of it and showed no candidates).
"""
import ast
import json
import re
import sys
from functools import lru_cache
from pathlib import Path
from zipfile import ZipFile

root = Path(__file__).resolve().parents[1]
package = Path(sys.argv[1]) if len(sys.argv) > 1 else root / "build/android/arm64-v8a/release/JavaChat.mcmod"
with ZipFile(package) as z:
    ui = json.loads(z.read("resources/minecraft_resource_packs/JavaChatHud/ui/chat_screen.json"))
    pack_id = json.loads(z.read("resources/minecraft_resource_packs/JavaChatHud/manifest.json"))["header"]["uuid"]

# 0. The native part finds the pack by this id to keep it above a server's packs.
native = re.search(r"UiPack\{0x([0-9a-f]{16}), 0x([0-9a-f]{16})\}", (root / "src/PackPin.hpp").read_text(encoding="utf-8"))
assert "".join(native.groups()) == pack_id.replace("-", ""), pack_id


def walk(node, path=""):
    if isinstance(node, dict):
        yield path, node
        for key, child in node.items():
            yield from walk(child, f"{path}/{key}")
    elif isinstance(node, list):
        for i, child in enumerate(node):
            yield from walk(child, f"{path}[{i}]")


# 1. The candidate grid must be the game's: it asks the grid how many rows fit
# (#get_grid_size), so a grid whose height depends on its rows never gets any.
grids = [path for path, node in walk(ui) if node.get("type") == "grid"]
assert not grids, f"custom candidate grid replaces the fixed-height one: {grids}"
overridden = [key for key in ui if key.split("@")[0].split("/")[0] == "auto_complete_panel"]
assert not overridden, overridden
panel = ui["commands_panel"]
for key in ("controls", "bindings", "visible", "type"):
    assert key not in panel, f"commands_panel overrides {key}"
assert "scrolling_panel" not in json.dumps(panel)
print("PASS the game's own candidate grid is kept")

# 2. Row: numeric height, blank rows hide only their background, the button is the game's.
row = ui["auto_complete_panel_contents_with_item"]
height = row["size"][1]
assert isinstance(height, int) and height >= 16
assert "bindings" not in row, "a hidden row may never be shown again"
background = row["controls"][0]["bg"]
raw_binding = dict(binding_type="collection", binding_name="#auto_complete_text",
                   binding_name_override="#raw", binding_collection_name="auto_complete")
assert background["bindings"][0] == raw_binding == ui["jchat_word"]["bindings"][0]
button = row["controls"][-1]["autocomplete_button@common.button"]
assert button["$pressed_button_name"] == "button.click_autocomplete"
touch, focus = button["button_mappings"]
assert touch["to_button_id"] == focus["to_button_id"] == button["$pressed_button_name"]
assert touch["mapping_type"] == "pressed" and touch["handle_select"] and not touch["handle_deselect"]
# The game reports #is_autocomplete_suggestion only in the developer console (flag 0xA3B of the
# controller), so a button bound to it never exists in the normal chat. The click handler reads
# #collection_index, which collection_details supplies.
assert "is_autocomplete_suggestion" not in json.dumps(ui)
assert button["bindings"] == background["bindings"] + [
    dict(binding_type="collection_details", binding_collection_name="auto_complete")]
# One label per row, inside the background, so texts can never be drawn over each other.
# (Up to 0.2.11 a row had 33 labels and an expression chose one; the user saw them overlap.)
assert json.dumps(row).count("@chat.jchat_word") == 1 and len(row["controls"]) == 2
assert background["controls"] == [{"word@chat.jchat_word": {}}]
word = ui["jchat_word"]
assert background["size"][0].startswith("100%c") and word["size"] == ["default", "default"]
assert ui["jchat_selected"]["type"] == "image", "highlight must not repeat the labels"
print("PASS row template, touch mapping, one label per row")


# 3. Expressions, with string constants kept or trimmed by the game (the device hints at trimming).
@lru_cache(None)
def parse(expr):
    return ast.parse(re.sub(r"#(\w+)", r"\1", expr).replace(" = ", " == "), mode="eval").body


def value(node, env, trim):
    if isinstance(node, ast.Constant):
        return node.value.strip() if trim and node.value.strip() else node.value
    if isinstance(node, ast.Name):
        return env[node.id]
    if isinstance(node, ast.UnaryOp) and isinstance(node.op, ast.Not):
        return not value(node.operand, env, trim)
    if isinstance(node, ast.Compare) and isinstance(node.ops[0], ast.Eq):
        return value(node.left, env, trim) == value(node.comparators[0], env, trim)
    if isinstance(node, ast.BinOp):
        a, b = value(node.left, env, trim), value(node.right, env, trim)
        if isinstance(node.op, ast.Sub):
            return a.replace(b, "")
    raise AssertionError(ast.dump(node))


for trim in (True, False):
    token = word["bindings"][1]["source_property_name"]
    for raw in ("msg - ささやき", "§7give§r - プレイヤーにアイテムを与えます", "/tp <x y z: x y z> [checkForBlocks: Boolean]", "-5 ~ -27", "@a"):
        assert value(parse(token), dict(raw=raw), trim) == re.sub("§.", "", raw), (raw, trim)
    visible = background["bindings"][-1]["source_property_name"]
    for raw, expected in (("", False), (" ", False), ("msg - send", True), ("日本語", True)):
        assert value(parse(visible), dict(raw=raw), trim) == expected
print("PASS whole text with its description, without colour codes; blank rows")


# 4. Layout. 127 units is the screen above the keyboard on the 0.2.2 device screenshot.
def units(size, total):
    if isinstance(size, int):
        return size
    m = re.fullmatch(r"(\d+)%(?: ([+-]) (\d+)px)?", size)
    assert m, size
    return total * int(m[1]) / 100 + int(m[3] or 0) * (-1 if m[2] == "-" else 1)


bar = ui["chat_screen_content/chat_bottom_panel"]
edit = ui["jchat_text_edit_box@chat.text_edit_box"]
parts = {key.split("@")[0]: value for c in bar["controls"] for key, value in c.items()}
assert bar["offset"] == [0, 0] and bar["size"][0] == "100%", "the bar touches the bottom and both edges"
assert bar["size"][1] == bar["min_size"][1] <= 16, "the bar is thin"
# The touch area is three times the visible bar and grows upwards (user request); the text stays in the bar.
text_box = parts["text_box"]
assert edit["size"][1] == 3 * bar["size"][1] and text_box["anchor_from"] == text_box["anchor_to"] == "bottom_left"
assert edit["$text_edit_clipping_panel_size"][1] == bar["size"][1]
assert edit["$text_offset"][1] == (edit["size"][1] - bar["size"][1]) / 2, "text is not centred in the bar"
# The candidates (game layer 4) stay above it, so their lowest row keeps its taps.
assert "layer" not in panel and bar["layer"] + text_box["layer"] < 4
# Include the last height before eight whole rows fit, and the exact boundary.
for w, h, rows in [(543, 127, 6), (543, 244, 8), (480, 135, 7), (426, 113, 5),
                   (480, 100, 5), (640, 225, 8), (543, 147, 7), (543, 148, 8)]:
    text_end = units(edit["size"][0], w)
    left = {}
    for name in ("close", "send"):
        bw, bh = ui[f"jchat_{name}_button@chat.small_button"]["size"]
        assert bh == bar["size"][1]
        left[name] = w + parts[f"{name}_button"]["offset"][0] - bw
        # 142 of 2715 px on the right belong to the navigation bar while the keyboard is open.
        assert left[name] + bw <= w - 142 / 5, f"{name} is under the navigation bar"
    assert text_end == left["close"] and left["close"] + bw == left["send"], "parts overlap or leave a gap"
    pw, ph = [min(units(v, t), units(cap, t)) for v, t, cap in zip(panel["size"], (w, h), panel["max_size"])]
    bottom = h + panel["offset"][1]
    assert panel["offset"][0] >= 0 and panel["offset"][0] + pw <= w
    assert h - bar["size"][1] - 2 <= bottom <= h - bar["size"][1], "candidates sit on the input bar"
    assert bottom - ph >= 0 and ph <= h - 20, f"candidates are cut at {w}x{h}"
    assert ph // height == rows, (w, h, ph, height, rows)
assert bar["layer"] == 2, "keep the game's stacking order"
# Descriptions need the width; each row's background only covers its own text.
assert panel["max_size"] == ["100%", 8 * height], "limit the standard grid to eight rows"
assert background["alpha"] == 1, "history would show through the candidates"
print("PASS thin full-width bar at the bottom, 5-8 rows within the available height")

# 5. The native part draws the history in both states, so the game's must not be shown.
assert ui["chat_screen_content/messages_panel"] == {"visible": False}
assert ui["chat_screen_content/new_messages_button"]["ignored"] is True
print("PASS the game's history and unread button are hidden")
