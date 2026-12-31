"""File, Edit and Tools menu cases: Options, Save As, profiles folder, Split grouped
bars and editor Appearance. Real X input only."""

import json
from copy import deepcopy
from pathlib import Path
from typing import Any

from automation_walkthrough import require
from overlay_walkthrough import lround

STATUS = "Save / reload outcome"
APPEARANCE = "Appearance — LayerE"
OPTIONS = "Options — LayerE"
WINDOW_FILL = [0x1F, 0x1F, 0x1F]  # The presets' shared neutral window colour.
# Selected rows: about a quarter of the preset accent over the window colour.
COPPER_SELECTION = [0x4A, 0x39, 0x29]
TEAL_SELECTION = [0x2C, 0x42, 0x3F]
TASKS = "Detected tasks — LayerE"
GAME = "LayerC Automation Fixture"
CYAN = [80, 186, 200]  # The fixture profile's bar fill, as walkthrough.py samples it.
EXPECTED = {
    "tools-options-save-as": "Options exposes interface settings without Windows switches; File > "
    "Open profiles folder reports the store path; Save As writes one "
    "renamed copy with the same cooldowns, which Delete then removes.",
    "split-grouped-bars": "A bar shared by two cooldowns splits into two single-cooldown bars "
    "stacked around the shared anchor, autosaves, and undoes exactly; "
    "without a shared bar Edit > Split grouped bars is unavailable, "
    "as in the Windows editor, and the profile is unchanged.",
    "editor-appearance": "Without a saved appearance the editor paints Graphite / Copper; Tools > "
    "Options > Customize colors previews a preset live, advanced colors exposes the role list "
    "by keyboard, OK saves to editor-appearance.json, Cancel restores the "
    "saved look, and Apply saves System without closing the dialog.",
    "detected-tasks-placement": "Ctrl+T lists the game (never LayerE) with its executable and PID; "
    "Use selected task with Match its folder autosaves the matcher; "
    "Position on window maps the preview to the game window, a drag "
    "moves LayerD's overlay on the game, and both edits undo exactly.",
}


def placement_frame(inspect, bounds, game):
    """Measure the outlined target, not the Actual size strip below it."""
    x, y, w, h = bounds
    mid = x + w // 2
    runs = inspect(region=[mid, y, 1, h], runs=True)["runs"]
    require(len(runs) > 1 and runs[1][0] == runs[1][1], "no single-pixel top edge in the preview")
    top, _, border = runs[1]
    rgb = list(bytes.fromhex(border))
    edge = inspect(region=[x, top, w, 1], rgb=rgb)
    width = edge["count"]
    require(
        width > 1 and abs(edge["meanX"] - mid) <= 1,
        f"preview top edge is missing or off centre: {edge}",
    )
    left = round(edge["meanX"] - (width - 1) / 2)
    side = inspect(region=[left, top, 1, y + h - top], runs=True)["runs"][0]
    height = side[1] - top + 1
    require(
        side[2] == border
        and height > 1
        and abs(width * game["height"] - height * game["width"])
        <= max(game["width"], game["height"]),
        f"preview frame does not match target aspect: {width}x{height}",
    )
    bottom = inspect(region=[left, top + height - 1, width, 1], rgb=rgb)
    require(bottom["count"] == width, "incomplete preview bottom edge")
    return left, top, width, height


class ToolsWalk:
    def status_text(self: Any, nodes=None):
        return self.find("text", STATUS, nodes).get("text", "")

    def menu_item(self: Any, menu, downs, label):
        self.key(menu, label + "-menu")
        for step in range(downs):
            self.key("Down", f"{label}-down-{step}")
        self.key("Return", label)

    def menu_command(self: Any, menu, name, mnemonic, label):
        # Disabled entries are skipped by Down. Check the open menu before
        # using its access key, especially for destructive commands.
        self.key(menu, label + "-menu")
        item = self.find("menu item", name, showing=True)
        require(item["enabled"], f"{name} is disabled")
        self.key(mnemonic, label)

    def window_pixels(self: Any, label, *colours):
        self.capture(label)
        editor = self.window("LayerE")
        width, height = self.shot["screen"]
        region = [
            max(0, editor["x"]),
            max(0, editor["y"]),
            min(editor["width"], width - editor["x"]),
            min(editor["height"], height - editor["y"]),
        ]
        return [
            self.request("inspect", screenshot=self.shot["screenshot"], rgb=rgb, region=region)[
                "count"
            ]
            for rgb in colours
        ]

    def window_fill_pixels(self: Any, label):
        return self.window_pixels(label, WINDOW_FILL)[0]

    def cyan_near(self: Any, game, center_x, half_width, shot=None):
        # Overlay pixels in a column band of the game window. Other profiles that
        # match the fixture (an earlier case imports a copy) draw their own bars,
        # so a whole-window mean cannot isolate the moved panel.
        shot = shot or self.shot
        width, height = shot["screen"]
        left = max(0, game["x"], int(center_x - half_width))
        right = min(width, game["x"] + game["width"], int(center_x + half_width))
        region = [
            left,
            max(0, game["y"]),
            max(1, right - left),
            min(game["height"], height - game["y"]),
        ]
        return self.request("inspect", screenshot=shot["screenshot"], rgb=CYAN, region=region)

    def window_open(self: Any, prefix, nodes):
        return any(node["depth"] == 1 and node["name"].startswith(prefix) for node in nodes)

    def open_appearance(self: Any, label):
        self.key("ctrl+comma", label + "-options")
        self.until(lambda n: self.window_open(OPTIONS, n), "Options did not open")
        self.press("Customize colors...", label + "-colors")
        self.until(lambda n: self.window_open(APPEARANCE, n), f"Appearance did not open ({label})")
        self.capture(label + "-shown")

    def wait_closed(self: Any, prefix, label):
        self.until(lambda n: not self.window_open(prefix, n), f"{prefix} stayed open")
        self.capture(label)

    def case_tools_options_save_as(self: Any):
        self.focus("LayerE", "tools-focused")
        self.select_fixture("tools-fixture")
        self.key("ctrl+comma", "options-opened")
        self.until(lambda n: self.window_open(OPTIONS, n), "Ctrl+, did not open Options")
        names = {node["name"] for node in self.nodes()}
        require(
            {"Text size", "Theme preset", "Customize colors...", "Show advanced settings"} <= names
            and not {"Install updates when LayerC starts", "Enable visual recognition"} & names,
            "Linux Options must show interface settings without Windows switches",
        )
        self.press("Cancel", "options-closed")
        self.wait_closed(OPTIONS, "options-dismissed")
        self.menu_command("alt+f", "Open profiles folder", "f", "folder-opened")
        folder = self.until(
            lambda n: (
                (t := self.status_text(n))
                and "profiles folder" in t
                and "/layerc/profiles" in t
                and t
            ),
            "Open profiles folder showed no outcome with the path",
        )
        # Opening the folder can give the file manager keyboard focus.
        self.capture("after-file-manager")
        self.focus("LayerE", "return-from-file-manager")
        before = self.store()
        original = self.profile()[0]["json"]
        self.key("ctrl+shift+s", "save-as-opened")
        self.until(lambda _: self.dialog(), "Save As did not ask for a name")
        self.key("ctrl+a", "save-as-select")
        self.act("type", "save-as-typed", text="Saved as copy")
        self.key("Return", "save-as-accepted")
        self.until(
            lambda _: len(set(self.store()) - set(before)) == 1,
            "Save As did not write one new profile",
        )
        added = (set(self.store()) - set(before)).pop()
        copy = self.store()[added]["json"]
        require(
            copy["name"] == "Saved as copy"
            and copy["id"] != original["id"]
            and copy["cooldowns"] == original["cooldowns"]
            and copy["panels"] == original["panels"],
            f"Save As did not write a renamed copy: {copy!r}"[:400],
        )
        require(self.profile()[0]["json"] == original, "Save As changed the original profile")
        self.menu_command("alt+f", "Delete profile...", "l", "save-as-delete-prompt")
        self.until(lambda _: self.dialog(), "Delete did not prompt for the copy")
        self.press("Delete", "save-as-deleted")
        self.until(lambda _: added not in self.store(), "Delete kept the Save As copy")
        require(set(self.store()) == set(before), "the store differs after removing the copy")
        self.select_fixture("tools-fixture-again")
        return f"Options shown; {folder.splitlines()[0]!r}; Save As wrote {added}, then deleted"

    def case_split_grouped_bars(self: Any):
        self.focus("LayerE", "split-focused")
        self.select_fixture("split-fixture")
        original = self.profile()[0]["json"]
        # As in the Windows editor, Split is unavailable until a bar is shared.
        # Keyboard navigation skips inactive items, so read the exported state
        # instead of walking to it.
        self.key("alt+e", "split-none-menu")
        item = self.until(
            lambda n: next(
                (
                    node
                    for node in n
                    if node["role"] == "menu item"
                    and node["name"].replace("&", "") == "Split grouped bars"
                    and node.get("showing")
                ),
                None,
            ),
            "Edit did not show Split grouped bars",
        )
        require(not item["enabled"], "Split grouped bars is available without a shared bar")
        self.key("Escape", "split-none-closed")
        require(self.profile()[0]["json"] == original, "opening Edit changed the profile")

        # The ordered item editor deliberately authors typed panels, which
        # Split must preserve (IDs may be automation targets). Import a legacy
        # grouped-panel input through the normal UI instead of writing a store
        # file or making the product drop typed identity to satisfy this case.
        filename = "split-legacy-fixture.json"
        before = set(self.store())
        require(filename not in before, "the split import fixture already exists")
        fixture = deepcopy(original)
        fixture.update(
            id="split-legacy-fixture", name="Split legacy fixture", schemaVersion=4, modules=[]
        )
        first = deepcopy(original["cooldowns"][0])
        second = deepcopy(first)
        second.update(id="split-second", name="Second cooldown")
        fixture["cooldowns"] = [first, second]
        fixture["cooldownGroups"] = []
        grouped = deepcopy(original["panels"][0])
        grouped.pop("items", None)
        grouped["cooldowns"] = [first["id"], second["id"]]
        fixture["panels"] = [grouped]
        external = Path(self.state()["exchange"]) / filename
        external.write_text(json.dumps(fixture, ensure_ascii=False) + "\n", encoding="utf-8")
        self.key("ctrl+o", "split-import-open")
        self.choose("Import", str(external), "split-import-chosen")
        for button in ("Review", "Import"):
            self.until(lambda _: self.dialog(), f"split import stopped before {button}")
            self.press(button, "split-import-" + button.lower())
        added = self.until(
            lambda _: set(self.store()) - before or None, "split import added no profile"
        )
        require(len(added) == 1, f"split import added {sorted(added)}")
        filename = next(iter(added))
        profile = lambda: self.profile(filename)[0]  # noqa: E731
        snapshot = profile()["json"]
        require(
            snapshot["panels"][0]["cooldowns"] == grouped["cooldowns"]
            and "items" not in snapshot["panels"][0],
            "the imported panel is not legacy grouped",
        )
        self.key("ctrl+1", "split-import-profile-page")
        self.row(self.row_of(snapshot["name"]), "split-import-selected")
        self.menu_command("alt+e", "Split grouped bars", "b", "split-applied")
        self.autosaved("split-saved", lambda: len(profile()["json"]["panels"]) == 2)
        panels = profile()["json"]["panels"]
        ids = [p["id"] for p in panels]
        require(
            [p["cooldowns"] for p in panels] == [[c] for c in grouped["cooldowns"]]
            and len(set(ids)) == 2
            and all(p["style"] == "bar" and p["anchorX"] == grouped["anchorX"] for p in panels)
            and panels[0]["anchorY"] < grouped["anchorY"] < panels[1]["anchorY"]
            and abs((panels[0]["anchorY"] + panels[1]["anchorY"]) / 2 - grouped["anchorY"]) < 1e-6,
            f"the split bars are not stacked single-cooldown bars: {panels!r}"[:500],
        )
        self.menu_item("alt+e", 1, "split-undone")
        self.autosaved("split-undo-saved", lambda: profile()["json"] == snapshot)
        self.menu_command("alt+f", "Delete profile...", "l", "split-delete-prompt")
        self.until(lambda _: self.dialog(), "Delete did not prompt for the split fixture")
        self.press("Delete", "split-fixture-deleted")
        self.until(lambda _: set(self.store()) == before, "the split fixture was not removed")
        external.unlink()
        self.select_fixture("split-original-restored")
        require(
            self.profile()[0]["json"] == original, "the split case changed the original profile"
        )
        self.base_hash = self.profile()[0]["sha256"]
        return f"legacy bars {ids} split and undid exactly; imported fixture deleted; original unchanged"

    def case_editor_appearance(self: Any):
        self.focus("LayerE", "appearance-focused")
        require(
            self.state()["editorAppearance"] is None, "an appearance file exists before the case"
        )
        default, copper = self.window_pixels("appearance-default", WINDOW_FILL, COPPER_SELECTION)
        require(
            default > 20000 and copper > 0,
            f"no saved appearance did not paint Graphite / Copper ({default} neutral, "
            f"{copper} copper selection pixels)",
        )
        self.open_appearance("appearance-opened")
        self.automation_choice("Preset", 1, "appearance-teal")
        self.click(self.find("button", "OK", self.in_window(APPEARANCE)), "appearance-applied")
        self.wait_closed(APPEARANCE, "appearance-save-closed")
        require(self.state()["editorAppearance"] is None, "the nested dialog committed the draft")
        self.press("OK", "options-saved")
        self.wait_closed(OPTIONS, "options-save-closed")
        self.until(
            lambda n: "Options saved." in self.status_text(n),
            "OK did not report the saved appearance",
        )
        saved = self.state()["editorAppearance"]
        require(
            saved == {"appearanceVersion": 1, "theme": "teal"},
            f"editor-appearance.json is unexpected: {saved!r}",
        )
        teal, selection, stale = self.window_pixels(
            "appearance-teal-painted", WINDOW_FILL, TEAL_SELECTION, COPPER_SELECTION
        )
        require(
            teal > 20000 and selection > 0 and stale == 0,
            f"the editor was not repainted Teal ({teal} neutral; selection pixels "
            f"{copper} copper -> {selection} teal, {stale} copper left)",
        )
        self.open_appearance("appearance-reopened")
        self.automation_choice("Preset", 3, "appearance-system-preview")
        previewed = self.window_fill_pixels("appearance-system-previewed")
        require(
            previewed < teal // 10, f"System was not previewed live ({previewed} neutral pixels)"
        )
        self.click(
            self.find("button", "Cancel", self.in_window(APPEARANCE)), "appearance-cancelled"
        )
        self.wait_closed(APPEARANCE, "appearance-cancel")
        self.press("Cancel", "options-cancelled")
        self.wait_closed(OPTIONS, "options-cancel-closed")
        restored = self.window_fill_pixels("appearance-cancel-restored")
        require(
            restored > teal // 2 and self.state()["editorAppearance"] == saved,
            f"Cancel did not restore the applied look ({restored} pixels)",
        )
        self.open_appearance("appearance-final")
        self.automation_choice("Preset", 3, "appearance-system")
        self.find("button", "Hide advanced colors")
        self.key("alt+r", "appearance-control-role")
        self.key("Down", "appearance-next-role")
        nodes = self.nodes()
        roles = self.find("list", "Control role", nodes)
        rows = []
        for node in nodes[nodes.index(roles) + 1 :]:
            if node["depth"] <= roles["depth"]:
                break
            if node["role"] == "list item":
                rows.append(node)
        require(
            len(rows) == 10
            and [row["name"] for row in rows if row.get("selected")] == ["Menu bar"]
            and rows[1].get("focused"),
            "Alt+R and Down did not select and focus Menu bar",
        )
        self.key("alt+d", "appearance-disabled-focus")
        self.until(
            lambda n: self.keyboard_focus("Role disabled", n),
            "Alt+D did not focus the selected role's Disabled field",
        )
        self.type_into("entry", "Role disabled", "invalid", "appearance-malformed")
        self.click(self.find("button", "Hide advanced colors"), "appearance-collapsed")
        self.click(self.find("button", "OK", self.in_window(APPEARANCE)), "appearance-refused")
        self.until(
            lambda n: (
                self.keyboard_focus("Role disabled", n)
                and self.find("entry", "Role disabled", n).get("text") == "invalid"
            ),
            "OK did not reveal and focus the malformed role field",
        )
        require(self.state()["editorAppearance"] == saved, "refused OK changed the saved preset")
        self.click(self.find("button", "Reset selected"), "appearance-reset-role")
        self.until(
            lambda n: not self.find("entry", "Role disabled", n).get("text"),
            "Reset selected left the malformed override in the field",
        )
        self.click(self.find("button", "OK", self.in_window(APPEARANCE)), "appearance-system-draft")
        self.wait_closed(APPEARANCE, "appearance-draft-closed")
        self.press("Apply", "appearance-system-applied")
        require(
            self.window_open(OPTIONS, self.nodes())
            and self.state()["editorAppearance"] == {"appearanceVersion": 1, "theme": "system"},
            "Apply did not save System and keep Options open",
        )
        self.click(self.find("button", "Cancel"), "appearance-after-apply")
        self.wait_closed(OPTIONS, "appearance-system-closed")
        self.until(
            lambda n: "Options saved." in self.status_text(n),
            "Cancel after Apply did not report the saved System appearance",
        )
        require(
            self.state()["editorAppearance"] == {"appearanceVersion": 1, "theme": "system"},
            "System was not persisted",
        )
        final = self.window_fill_pixels("appearance-system-restored")
        require(final < teal // 10, f"System did not restore FLTK's colours ({final} pixels)")
        return (
            f"neutral window pixels {default} (Copper) -> {teal} (Teal) -> {previewed} "
            f"(preview) -> {restored} (Cancel) -> {final} (System); selection pixels "
            f"{copper} copper -> {selection} teal"
        )

    def named(self: Any, name_part, nodes):
        return [n for n in nodes if name_part in (n.get("name") or "")]

    def case_detected_tasks_placement(self: Any):
        self.focus("LayerE", "tasks-focused")
        self.select_fixture("tasks-fixture")
        snapshot = self.profile()[0]["json"]
        self.key("ctrl+t", "tasks-opened")
        self.until(lambda n: self.window_open(TASKS, n), f"Ctrl+T did not open {TASKS}")
        nodes = self.nodes()
        tasks = self.find("list", "Detected tasks", nodes)
        start = nodes.index(tasks)
        rows = [
            n["name"]
            for n in nodes[start + 1 :]
            if n["depth"] == tasks["depth"] + 1 and n["role"] == "list item"
        ]
        game_rows = [
            i for i, row in enumerate(rows) if row.startswith("lctest.exe") and GAME in row
        ]
        require(
            len(game_rows) == 1 and not any("LayerE" in row for row in rows),
            f"Detected tasks rows are unexpected: {rows!r}",
        )
        require(
            rows[game_rows[0]].split("\t")[-1].isdigit(), f"the game row names no PID: {rows!r}"
        )
        x, y, w, _ = tasks["extents"]
        self.act("click", "tasks-first-row", x=x + w // 2, y=y + 10)
        for step in range(game_rows[0]):
            self.key("Down", f"tasks-row-down-{step}")
        path = self.until(
            lambda n: next(
                (m for node in n if (m := node.get("name") or "").endswith("/lctest.exe")), None
            ),
            "the selected game row shows no executable path",
        )
        folder = path.split("/")[-2]
        self.click(self.find("check box", "Match its folder"), "tasks-match-folder")
        self.click(self.find("button", "Use selected task"), "tasks-use")
        self.autosaved(
            "tasks-use-saved",
            lambda: self.profile()[0]["json"]["game"].get("executablePathContains") == folder,
        )
        require(
            self.profile()[0]["json"]["game"]["executableName"] == "lctest.exe",
            "Use selected task changed the executable name",
        )
        self.click(
            self.find("button", "Position on window", self.in_window(TASKS)), "tasks-position"
        )
        self.until(
            lambda n: not self.window_open(TASKS, n), f"Position on window kept {TASKS} open"
        )
        status = self.until(
            lambda n: (t := self.status_text(n)).startswith(f'Positioning on "{GAME}"') and t,
            "positioning did not start on the game window",
        )
        game = self.window(GAME)
        self.focus(GAME, "placement-game")
        self.key("e", "placement-overlay-before")
        before = self.overlay_x()
        before_shot = self.shot
        self.focus("LayerE", "placement-editor")
        self.key("ctrl+4", "placement-panels")
        preview = next(n for n in self.nodes() if (n.get("name") or "") == "Local panel preview")

        def inspect(**args):
            return self.request("inspect", screenshot=self.shot["screenshot"], **args)

        fx, fy, fw, fh = placement_frame(inspect, preview["extents"], game)
        panel = self.profile()[0]["json"]["panels"][0]
        sx, sy = fx + lround(panel["anchorX"] * fw), fy + lround(panel["anchorY"] * fh)
        target = max(0.1, panel["anchorX"] - 0.4)
        self.act("drag", "placement-drag", x=sx, y=sy, to_x=fx + lround(target * fw), to_y=sy)
        self.autosaved(
            "placement-saved",
            lambda: abs(self.profile()[0]["json"]["panels"][0]["anchorX"] - target) < 0.02,
        )
        moved = self.profile()[0]["json"]["panels"][0]
        require(
            abs(moved["anchorY"] - panel["anchorY"]) < 0.02, f"the drag changed anchorY: {moved!r}"
        )
        self.focus(GAME, "placement-game-after")
        self.key("e", "placement-overlay-after")
        after = self.overlay_x()
        # The overlay centres the bar on the anchor; the band is narrower than the move.
        band = 0.15 * game["width"]
        expected = game["x"] + target * game["width"]
        require(
            self.cyan_near(game, expected, band, before_shot)["count"] < 100,
            f"a bar was already near x={expected:.0f} before the drag",
        )
        found = self.cyan_near(game, expected, band)
        require(
            found["count"] > 100 and abs(found["meanX"] - expected) < 0.05 * game["width"],
            f"the overlay did not follow: no bar near x={expected:.0f} ({found!r}); "
            f"window mean {before:.1f} -> {after:.1f}",
        )
        after = found["meanX"]
        self.focus("LayerE", "placement-end-focus")
        # Ctrl+4 may have scrolled the preview corner's button out of view.
        self.key("ctrl+1", "placement-end-top")
        self.click(self.find("button", "End positioning"), "placement-ended")
        self.until(
            lambda n: "Positioning on the window ended." in self.status_text(n),
            "End positioning reported nothing",
        )
        for step in range(2):
            self.menu_item("alt+e", 1, f"placement-undo-{step}")
        self.autosaved("placement-undone", lambda: self.profile()[0]["json"] == snapshot)
        self.base_hash = self.profile()[0]["sha256"]
        return (
            f"{len(rows)} rows; folder set; {status.split(':')[0]}; anchorX "
            f"{panel['anchorX']:.3f} -> {moved['anchorX']:.3f}; overlay {before:.1f} -> {after:.1f}"
        )
