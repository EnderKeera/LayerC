#!/usr/bin/env python3
"""Scripted walkthrough of the Linux LayerE X11 editor, driven through the bridge.

Uses exactly the protocol an interactive agent uses: capture, cite the fresh
screenshot for one action, capture again, then verify the accessibility tree,
pixels, the durable profile store and daemon state. Targets are found by
accessible role and name; every action is real X input except the explicit
semantic accessibility check. Writes cases.json; exits nonzero unless every
required case passes. A failure leaves later cases blocked, never passed.
"""

import argparse
import json
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from a11y import accessibility_fault  # noqa: E402
from automation_walkthrough import AutomationWalk  # noqa: E402
from autosave_walkthrough import AutosaveWalk  # noqa: E402
from bridge import call  # noqa: E402
from cases import EXPECTED  # noqa: E402 -- the ordered required-case manifest
from device_walkthrough import DeviceWalk  # noqa: E402
from items_walkthrough import ItemsWalk  # noqa: E402
from overlay_walkthrough import OverlayWalk  # noqa: E402
from parity_walkthrough import IMPORT, ParityWalk, reviewed_destinations  # noqa: E402
from runtime_walkthrough import RuntimeWalk  # noqa: E402
from tools_walkthrough import ToolsWalk  # noqa: E402
from visual_walkthrough import VisualWalk  # noqa: E402

EDITOR = "LayerE"  # Title prefix; the title also names the open profile.
GAME = "LayerC Automation Fixture"
CYAN = [80, 186, 200]
MINIMUM = (880, 560)  # Main client at the kit's 12 px geometry floor.
PROFILE = "fixture.json"
STATUS = "Save / reload outcome"
DAEMON = "LayerD status and capability faults"
DEFERRED = {
    "later-parity": "Wayland provider and portal cases run in --mode wayland and "
    "tools/linux-portal-consent-tests.sh, not in this X11 walkthrough",
}


class Failure(Exception):
    pass


def check(condition, message):
    if not condition:
        raise Failure(message)


def flatten(node, depth=0, out=None):
    out = [] if out is None else out
    if node:
        out.append({**{k: v for k, v in node.items() if k != "children"}, "depth": depth})
        for child in node.get("children", []):
            flatten(child, depth + 1, out)
    return out


def center(node):
    check("extents" in node, f"{node['role']} {node['name']!r} has no screen rectangle")
    x, y, w, h = node["extents"]
    check(w > 0 and h > 0, f"{node['role']} {node['name']!r} has no on-screen extents")
    return x + w // 2, y + h // 2


class Walk(
    AutomationWalk,
    VisualWalk,
    AutosaveWalk,
    RuntimeWalk,
    DeviceWalk,
    ToolsWalk,
    ParityWalk,
    ItemsWalk,
    OverlayWalk,
):
    def __init__(self, session):
        self.session = session
        self.shot = {}
        self.shots = []
        self.notes = {}
        self.base_hash = None

    # Protocol -----------------------------------------------------------
    def request(self, op, **args):
        response = call(self.session, {"op": op, **args})
        check(response.get("ok"), f"{op} failed: {response.get('error')}")
        return response

    def expect_rejected(self, request, reason, token=None):
        response = call(self.session, request, token=token)
        check(
            response.get("rejected") and reason in response.get("error", ""),
            f"expected rejection containing {reason!r}, got {response}",
        )

    def capture(self, name):
        self.shot = self.request("screenshot", name=name)
        self.shots.append(self.shot["relative"])
        return self.shot

    def act(self, op, label, **args):
        self.request(op, screenshot=self.shot["screenshot"], **args)
        return self.capture(label)

    def key(self, combo, label):
        return self.act("key", label, combo=combo)

    def window(self, prefix):
        # The accessibility tree can report a new dialog before X11 maps it.
        for attempt in range(3):
            if attempt:
                self.capture("recheck-window")
            for window in self.shot["windows"]:
                if window["name"].startswith(prefix):
                    return window
        raise Failure(f"window not visible: {prefix}")

    def focus(self, prefix, label):
        return self.act("activate", label, window=self.window(prefix)["id"])

    def show_advanced(self, label="advanced"):
        """Show advanced-only fields once (Ctrl+Shift+A)."""
        self.capture(label + "-start")
        self.basic_editor = self.window(EDITOR)
        self.focus(EDITOR, label + "-focus")
        self.key("ctrl+shift+a", label + "-on")

    def editor_settles(self, wanted, description, label, attempts=10):
        """Capture until the window manager has given the editor the wanted place."""
        for attempt in range(attempts):
            self.capture(f"{label}-{attempt}")
            editor = self.window(EDITOR)
            if wanted(editor):
                return editor
            time.sleep(0.2)
        raise Failure(f"{description}: {editor}")

    def framed_on_screen(self, editor):
        """The window with its title bar and borders, not only its client area."""
        check(editor.get("frame"), f"the window manager reports no frame: {editor}")
        left, right, top, bottom = editor["frame"]
        width, height = self.shot["screen"]
        return (
            top > 0
            and editor["x"] >= left
            and editor["y"] >= top
            and editor["x"] + editor["width"] + right <= width
            and editor["y"] + editor["height"] + bottom <= height
        )

    def advanced_round_trip(self, label):
        """Advanced settings are shown: hide them and show them again. The
        window grows only when they need more height than it already has."""

        def same_place(editor, target):
            return all(abs(editor[key] - target[key]) <= 1 for key in ("x", "y", "width", "height"))

        def fitted(editor):
            return editor["height"] >= self.basic_editor["height"] and self.framed_on_screen(editor)

        def controls(visible):
            # Bindings is an advanced group, and this is its last control.
            self.until(
                lambda nodes: (self.shown("button", "Add mouse", nodes) is not None) == visible,
                f"the advanced controls are {'not shown' if visible else 'still shown'}",
            )

        shown = self.editor_settles(
            fitted,
            "advanced settings did not keep the window's height, title bar and borders on screen",
            label + "-advanced",
        )
        controls(True)
        self.key("ctrl+shift+a", label + "-hide")
        self.editor_settles(
            lambda editor: same_place(editor, self.basic_editor),
            f"hiding the advanced settings did not give back {self.basic_editor}",
            label + "-basic",
        )
        controls(False)
        self.key("ctrl+shift+a", label + "-show")
        self.editor_settles(
            lambda editor: fitted(editor) and same_place(editor, shown),
            f"showing the advanced settings did not restore {shown} on screen",
            label + "-again",
        )
        controls(True)

    # Accessibility tree ---------------------------------------------------
    def nodes(self):
        tree = self.request("tree")
        check(tree.get("available"), f"accessibility tree unavailable: {tree.get('reason')}")
        return flatten(tree["tree"])

    def find(self, role, name=None, nodes=None, **match):
        for node in nodes if nodes is not None else self.nodes():
            if (
                node["role"] == role
                and (name is None or node["name"] == name)
                and all(node.get(k) == v for k, v in match.items())
            ):
                return node
        raise Failure(f"{role} {name!r} is not exported")

    def in_window(self, prefix, nodes=None):
        """The nodes of one window. Two windows may name a control alike."""
        nodes = nodes if nodes is not None else self.nodes()
        frames = [i for i, node in enumerate(nodes) if node["depth"] == 1] + [len(nodes)]
        for start, end in zip(frames, frames[1:]):
            if nodes[start]["name"].startswith(prefix):
                return nodes[start:end]
        raise Failure(f"no window {prefix!r} is exported")

    def shown(self, role, name, nodes):
        """The control if any of it is on screen. A snapshot omits what a
        scrolled-out group contains, so a missing node also means not shown."""
        return next(
            (n for n in nodes if n["role"] == role and n["name"] == name and n.get("showing")), None
        )

    def no_accessibility_fault(self, nodes):
        fault = accessibility_fault(
            n["name"] for n in nodes if n["role"] == "label" and n.get("showing")
        )
        check(fault is None, f"LayerE reports an accessibility fault: {fault!r}")

    def until(self, predicate, description, seconds=5.0):
        deadline = time.monotonic() + seconds
        while True:
            nodes = self.nodes()
            result = predicate(nodes)
            if result:
                return result
            check(time.monotonic() < deadline, description)
            time.sleep(0.2)

    def text(self, name, role="text"):
        return self.find(role, name).get("text", "")

    def reveal(self, role, name, label, presses=8):
        """Tab until a field clipped by a scroll view is showing.

        Snapshots omit the children of clipped containers, and LayerE scroll
        views follow keyboard focus, so the field is reached as a keyboard
        user reaches it.
        """
        for press in range(presses + 1):
            for node in self.nodes():
                if node["role"] == role and node["name"] == name and node.get("showing"):
                    return node
            if press < presses:
                self.key("Tab", f"{label}-tab-{press}")
        raise Failure(f"{role} {name!r} did not become visible by keyboard focus")

    def dialog(self):
        """The topmost dialog's subtree, or None."""
        nodes, dialogs = self.nodes(), []
        for index, node in enumerate(nodes):
            if node["depth"] == 1 and node["role"] == "dialog" and node.get("showing", True):
                subtree = []
                for child in nodes[index + 1 :]:
                    if child["depth"] <= 1:
                        break
                    subtree.append(child)
                dialogs.append((node, subtree))
        # The accessibility bridge preserves window order across activation.
        # A nested confirmation is not necessarily the first or last dialog.
        active = [
            item
            for item in dialogs
            if item[0].get("active") or any(child.get("focused") for child in item[1])
        ]
        check(
            len(active) <= 1 and (active or len(dialogs) <= 1),
            "multiple dialogs are visible without one active confirmation",
        )
        return active[0] if active else (dialogs[0] if dialogs else None)

    def click(self, node, label, **args):
        x, y = center(node)
        return self.act("click", label, x=x, y=y, **args)

    def type_into(self, role, name, text, label):
        x, y = center(self.find(role, name))
        return self.act("set_text", label, x=x, y=y, text=text)

    def press(self, button, label):
        found = self.dialog()
        if found is None:
            raise Failure(f"no dialog for {button!r}")
        return self.click(self.find("button", button, found[1]), label)

    def choose(self, title, path, label):
        """Type a path into the dialog's filename field and accept it."""
        found = self.until(lambda _: self.dialog(), f"{title} chooser did not open")
        check(found[0]["name"].startswith(title), f"unexpected dialog {found[0]['name']!r}")
        entry = next((n for n in found[1] if n["role"] == "entry"), None)
        check(entry is not None, "file chooser has no filename field")
        x, y = center(entry)
        self.act("set_text", label + "-path", x=x, y=y, text=path)
        return self.key("Return", label)

    def row(self, index, label, button=1):
        """Click a semantic row; wheel-scroll without selecting intermediate profiles."""
        for attempt in range(20):
            profiles, rows = self.profile_list()
            check(0 <= index < len(rows), f"profile row {index} does not exist")
            check(
                sum(bool(row.get("selected")) for row in rows) <= 1,
                "more than one profile row is selected",
            )
            row = rows[index]
            if row.get("showing", False):
                self.capture(label + "-target")
                return self.click(row, label, button=button)
            visible = [i for i, item in enumerate(rows) if item.get("showing", False)]
            check(visible, "the profile list has no visible semantic rows")
            check(
                index < visible[0] or index > visible[-1],
                f"profile row {index} is hidden inside the visible range",
            )
            x, y = center(profiles)
            self.capture(label + f"-scroll-{attempt}-before")
            self.act(
                "scroll",
                label + f"-scroll-{attempt}",
                x=x,
                y=y,
                steps=-6 if index < visible[0] else 6,
            )
        raise Failure(f"profile row {index} did not become visible after scrolling")

    # Store and runtime ------------------------------------------------------
    def state(self):
        return self.request("state")

    def profile(self, name=PROFILE):
        state = self.state()
        entry = next((p for p in state["profiles"] if p["name"] == name), None)
        if entry is None:
            raise Failure(f"profile entry {name} is missing")
        return entry, state["daemon"]

    def store(self):
        return {p["name"]: p for p in self.state()["profiles"]}

    def save(self, label):
        """Ctrl+S; the visible outcome must change across the Save itself."""
        before = self.text(STATUS)
        self.key("ctrl+s", label)
        after = self.until(
            lambda n: (t := self.find("text", STATUS, n).get("text", "")) != before and t,
            f"no visible outcome for {label}",
        )
        return after

    def overlay_x(self):
        game = self.window(GAME)
        width, height = self.shot["screen"]
        region = [
            max(0, game["x"]),
            max(0, game["y"]),
            min(game["width"], width - game["x"]),
            min(game["height"], height - game["y"]),
        ]
        found = self.request("inspect", screenshot=self.shot["screenshot"], rgb=CYAN, region=region)
        check(found["count"] > 100, f"overlay not visible over the game ({found['count']} px)")
        return found["meanX"]

    def editor_size(self):
        editor = self.window(EDITOR)
        return editor["width"], editor["height"]

    # Cases ------------------------------------------------------------------
    def case_bridge_guards(self):
        self.expect_rejected({"op": "state"}, "token", token="0" * 64)
        self.capture("guards")
        fresh = self.shot["screenshot"]
        self.expect_rejected(
            {"op": "click", "screenshot": fresh, "x": 99999, "y": 5}, "must be an integer in"
        )
        self.request("key", screenshot=fresh, combo="shift")  # Harmless action.
        self.expect_rejected({"op": "key", "screenshot": fresh, "combo": "shift"}, "predates")
        self.expect_rejected({"op": "launch_shell"}, "unknown operation")
        self.expect_rejected({"op": "inspect", "screenshot": fresh, "region": None}, "region")
        self.capture("guards-after")
        return "five invalid requests rejected; one harmless action performed"

    def case_startup(self):
        self.capture("startup")
        self.window(GAME)
        self.advanced_round_trip("startup")
        width, height = self.editor_size()
        check(
            width >= MINIMUM[0] and height >= MINIMUM[1], f"editor below minimum: {width}x{height}"
        )
        entry, daemon = self.profile()
        check(entry["kind"] == "file" and daemon["reachable"], "store or daemon not ready")
        self.base_hash = entry["sha256"]
        nodes = self.nodes()
        self.no_accessibility_fault(nodes)
        self.find("menu bar", "Main menu", nodes)
        return (
            f"editor {width}x{height}; {len(nodes)} accessible nodes; no accessibility fault shown"
        )

    def case_accessibility_semantics(self):
        # The semantic check reports through its response, not a screenshot.
        self.focus(EDITOR, "a11y-focused")
        report = self.request("a11y_check", screenshot=self.shot["screenshot"])
        self.capture("a11y-after")
        self.notes["a11y"] = {
            "checks": report.get("checks"),
            "error": report.get("error"),
            "traceback": report.get("traceback"),
        }
        # A bare assertion has no message: the failing line is in the traceback.
        where = (report.get("traceback") or "").strip().splitlines()[-3:]
        check(
            report.get("passed"),
            f"accessibility check failed: {report.get('error')} {' | '.join(where)}".rstrip(),
        )
        self.base_hash = self.profile()[0]["sha256"]
        return f"{len(report.get('checks') or [])} semantic checks passed"

    def keyboard_focus(self, name, nodes):
        return self.find("entry", name, nodes).get("focused")

    def case_keyboard_navigation(self):
        self.focus(EDITOR, "nav-focused")
        self.key("ctrl+1", "nav-profile-page")
        self.click(self.find("entry", "Profile name"), "nav-name-clicked")
        self.until(lambda n: self.keyboard_focus("Profile name", n), "click did not focus the name")
        self.key("Tab", "nav-tab-id")
        self.until(
            lambda n: self.find("text", "Profile ID (read-only)", n).get("focused"),
            "Tab did not reach Profile ID",
        )
        self.key("Tab", "nav-tab")
        self.until(lambda n: self.keyboard_focus("Application", n), "Tab did not reach Application")
        self.key("shift+Tab", "nav-shift-tab-id")
        self.until(
            lambda n: self.find("text", "Profile ID (read-only)", n).get("focused"),
            "Shift+Tab did not return to Profile ID",
        )
        self.key("shift+Tab", "nav-shift-tab")
        self.until(lambda n: self.keyboard_focus("Profile name", n), "Shift+Tab did not return")
        self.key("ctrl+2", "nav-cooldowns")
        self.until(
            lambda n: self.keyboard_focus("Cooldown name", n),
            "Ctrl+2 did not focus the selected cooldown's name",
        )
        self.key("ctrl+1", "nav-profile")
        self.until(lambda n: self.keyboard_focus("Profile name", n), "Ctrl+1 failed")
        before = self.store()
        self.key("alt+f", "nav-file-menu")
        self.key("Escape", "nav-menu-closed")
        check(self.store().keys() == before.keys(), "opening the File menu changed the store")
        return "Tab/Shift+Tab focus, Ctrl+2/Ctrl+1 slot focus, Alt+F menu opened and cancelled"

    def case_menus_context(self):
        self.focus(EDITOR, "menus-focused")
        before = self.store()
        x, y, w, h = self.find("list", "Profiles")["extents"]
        self.act("click", "context-empty", x=x + w // 2, y=y + h - 12, button=3)
        items = [n["name"] for n in self.nodes() if n["role"] == "menu item" and n["showing"]]
        check(items == ["New profile", "Import pack or JSON..."], f"empty profile menu: {items}")
        self.key("Escape", "context-empty-closed")
        check(self.store().keys() == before.keys(), "empty-area context menu changed the store")
        self.row(0, "context-row", button=3)
        for step in range(2):  # New profile, Duplicate.
            self.key("Down", f"context-row-down-{step}")
        self.key("Return", "context-duplicate")
        self.until(lambda n: "(copy)" in n[1]["name"], "Duplicate did not open the copy")
        self.save("copy-saved")
        added = set(self.store()) - set(before)
        check(len(added) == 1, f"saving the duplicate added {sorted(added)}")
        copy = added.pop()
        self.menu_command("alt+f", "Delete profile...", "l", "delete-prompt")
        self.until(lambda _: self.dialog(), "Delete did not prompt")
        self.key("Escape", "delete-cancelled")
        check(copy in self.store() and self.dialog() is None, "cancelled Delete removed the copy")
        self.menu_command("alt+f", "Delete profile...", "l", "delete-prompt-again")
        self.until(lambda _: self.dialog(), "Delete did not prompt again")
        self.press("Delete", "delete-confirmed")
        self.until(lambda _: copy not in self.store(), "confirmed Delete kept the copy")
        return (
            f"empty-area menu inert; row menu duplicated {copy}; Delete cancelled, then confirmed"
        )

    def case_profiles_crud(self):
        self.focus(EDITOR, "crud-focused")
        before = set(self.store())
        self.key("ctrl+n", "crud-new")
        self.key("ctrl+1", "crud-profile-page")
        self.type_into("entry", "Profile name", "Walkthrough profile", "crud-named")
        self.type_into("entry", "Application", "walk.exe", "crud-executable")
        self.save("crud-saved")
        added = set(self.store()) - before
        check(len(added) == 1, f"new profile did not save one file: {sorted(added)}")
        created = added.pop()
        data = self.store()[created]["json"]
        check(data["name"] == "Walkthrough profile" and data["enabled"], f"saved {data}")
        self.toggle_profile(False, "crud-disabled")
        self.save("crud-disabled-saved")
        check(not self.store()[created]["json"]["enabled"], "enabled flag not saved")
        self.key("ctrl+1", "crud-return-to-profile")
        self.type_into("entry", "Profile name", "Renamed once", "crud-renamed")
        self.key("Tab", "crud-rename-committed")
        self.key("ctrl+z", "crud-undo")
        self.until(
            lambda n: self.find("entry", "Profile name", n).get("text") == "Walkthrough profile",
            "undo did not restore the name",
        )
        self.key("ctrl+shift+z", "crud-redo")
        self.until(
            lambda n: self.find("entry", "Profile name", n).get("text") == "Renamed once",
            "redo did not reapply the name",
        )
        self.autosaved(
            "crud-redo-autosaved", lambda: self.store()[created]["json"]["name"] == "Renamed once"
        )
        # Valid edits are always saved now. Only an invalid pending raw buffer
        # should still require Cancel/Discard before leaving the document.
        self.key("ctrl+1", "crud-before-invalid")
        self.type_into("entry", "Profile name", "", "crud-invalid-name")
        fixture = self.row_of(self.profile()[0]["json"]["name"])
        self.row(fixture, "crud-dirty-switch")
        self.until(lambda _: self.dialog(), "dirty selection change did not prompt")
        self.press("Cancel", "crud-switch-cancelled")
        check("Renamed once" in self.window(EDITOR)["name"], "Cancel left the edited profile")
        self.row(fixture, "crud-dirty-switch-again")
        self.until(lambda _: self.dialog(), "dirty selection change did not prompt again")
        self.press("Discard", "crud-discarded")
        self.until(
            lambda n: "Walkthrough" not in n[1]["name"] and "Renamed" not in n[1]["name"],
            "Discard did not switch profiles",
        )
        check(
            self.store()[created]["json"]["name"] == "Renamed once",
            "discarded invalid edit reached the store",
        )
        self.notes["created"] = created
        return f"{created} created, disabled and saved; autosaved undo/redo; invalid switch cancelled then discarded"

    def profile_list(self):
        """The unique Profiles list and its own rows, in semantic display order."""
        for attempt in range(2):
            nodes = self.nodes()
            matches = [
                i
                for i, node in enumerate(nodes)
                if node["role"] == "list" and node["name"] == "Profiles"
            ]
            check(len(matches) == 1, "Profiles list is missing or ambiguous")
            start = matches[0]
            profiles = nodes[start]
            stop = next(
                (i for i in range(start + 1, len(nodes)) if nodes[i]["depth"] <= profiles["depth"]),
                len(nodes),
            )
            rows = [
                node
                for node in nodes[start + 1 : stop]
                if node["depth"] == profiles["depth"] + 1 and node["role"] == "list item"
            ]
            # After Save the list's bottom border can still be showing while
            # every row is clipped by the outer editor scroll pane.
            if profiles.get("showing", True) and (
                not rows or any(row.get("showing", True) for row in rows)
            ):
                return profiles, rows
            if attempt == 0:
                self.key("ctrl+1", "profiles-in-view")
        raise Failure("Profile shortcut did not reveal the Profiles list and its rows")

    def profile_rows(self, name):
        """Rows in this list only; names can legitimately repeat after import."""
        _, rows = self.profile_list()
        # Match the shared profile_list_text decorations, not a bare prefix:
        # an imported "Fixture (copy)" must not stand in for "Fixture".
        return [
            index
            for index, node in enumerate(rows)
            if node["name"] == name
            or node["name"] == name + "  (off)"
            or node["name"].startswith(name + "  —  ")
        ]

    def row_of(self, name):
        matches = self.profile_rows(name)
        if len(matches) == 1:
            return matches[0]
        raise Failure(f"profile row {name!r} is missing or ambiguous")

    def select_fixture(self, label):
        """Open the fixture profile through the list, by its current name."""
        profile = self.profile()[0]["json"]
        name = profile["name"]
        for index in self.profile_rows(name):
            self.row(index, label + f"-row-{index}")
            if self.text("Profile ID (read-only)") == profile["id"]:
                return
        raise Failure(f"fixture {name!r} with ID {profile['id']!r} did not open")

    def case_invalid_no_write(self):
        self.focus(EDITOR, "invalid-focused")
        self.select_fixture("invalid-fixture")
        self.base_hash = self.profile()[0]["sha256"]
        self.key("ctrl+2", "invalid-cooldowns")
        self.type_into("spin button", "Duration (seconds)", "nan", "invalid-typed")
        problem = "Not autosaved — finish the invalid field."
        typed = self.until(
            lambda n: (
                self.find("text", STATUS, n).get("text") == problem
                and any(
                    row["role"] == "label"
                    and row["name"] == "Use 0.001–86400 s."
                    and row["showing"]
                    for row in n
                )
                and problem
            ),
            "invalid duration did not show the status and inline range",
        )
        self.key("ctrl+s", "invalid-save")
        refused = self.text(STATUS)
        check(
            refused.startswith("Not saved. Invalid input: Duration"),
            f"Save did not report the invalid duration: {refused!r}",
        )
        check(
            self.profile()[0]["sha256"] == self.base_hash,
            "invalid input changed the durable profile",
        )
        return f"{typed!r} while typing; {refused!r} after Ctrl+S; profile bytes unchanged"

    def case_edit_commit_reload_overlay(self):
        self.focus(GAME, "game-focused")
        self.key("e", "overlay-before")
        before = self.overlay_x()
        self.focus(EDITOR, "editor-refocused")
        self.key("ctrl+2", "overlay-cooldowns")
        self.type_into("spin button", "Duration (seconds)", "3.25", "duration-typed")
        self.key("ctrl+4", "overlay-panels")
        self.type_into("entry", "X (0\u20131)", "0.75", "panel-typed")
        self.save("saved")
        entry, daemon = self.profile()
        profile = entry["json"] or {}
        check(profile["cooldowns"][0]["durationMs"] == 3250, "duration not saved")
        check(profile["panels"][0]["anchorX"] == 0.75, "panel X not saved")
        check(daemon["reachable"], "daemon stopped answering after reload")
        self.focus(GAME, "game-refocused")
        self.key("e", "overlay-after")
        after = self.overlay_x()
        check(after - before > 250, f"overlay did not move right: {before:.1f} -> {after:.1f}")
        self.base_hash = entry["sha256"]
        return f"durationMs 3250, anchorX 0.75; overlay meanX {before:.1f} -> {after:.1f}"

    def case_import_export(self):
        self.focus(EDITOR, "exchange-focused")
        state = self.state()
        exchange = state["exchange"]
        saved = self.profile()[0]["sha256"]
        self.key("ctrl+shift+e", "export-open")
        self.choose("Export", exchange + "/exported.json", "exported")
        files = self.state()["exchangeFiles"]
        check(files.get("exported.json") == saved, f"export did not write the saved bytes: {files}")
        before = set(self.store())
        self.key("ctrl+o", "import-cancel-open")
        # The chooser reopens in the export directory, which holds a non-UTF-8 name.
        self.until(
            lambda n: any("not-utf8" in x["name"] and "\ufffd" in x["name"] for x in n) or None,
            "the chooser's non-UTF-8 file name was not exported as valid UTF-8",
        )
        self.choose("Import", exchange + "/exported.json", "import-cancel-chosen")
        self.until(lambda n: self.window_open(IMPORT, n), "import checklist did not open")
        self.press("Review", "import-cancel-reviewed")
        self.press("Cancel", "import-cancelled")
        check(set(self.store()) == before, "a cancelled import wrote profiles")
        self.key("ctrl+o", "import-open")
        self.choose("Import", exchange + "/exported.json", "import-chosen")
        self.until(lambda n: self.window_open(IMPORT, n), "import checklist did not open")
        self.press("Select none", "import-empty")
        found = self.dialog()
        check(
            found and not any(n["enabled"] for n in found[1] if n["name"] in ("Review", "Import")),
            "empty import still offered a final action",
        )
        self.press("Select all", "import-included")
        self.press("Review", "import-reviewed")
        destinations = reviewed_destinations(self.dialog())
        check(
            len(destinations) == 1 and destinations[0].endswith(" — copy"),
            f"review did not show a copy destination: {destinations!r}",
        )
        check(set(self.store()) == before, "review published a profile before confirmation")
        self.press("Import", "import-confirmed")
        added = set(
            self.until(lambda _: set(self.store()) - before or None, "import added no profile")
        )
        check(
            added == {destinations[0].removesuffix(" — copy")},
            f"import wrote {sorted(added)} instead of {destinations[0]!r}",
        )
        self.notes["imported"] = sorted(added)
        return (
            f"exported saved bytes; cancelled import wrote nothing; copied import {sorted(added)[0]}; "
            "a non-UTF-8 file name was exported with U+FFFD"
        )

    def corner(self, window):
        _, right, _, bottom = window["frame"] or (0, 0, 0, 0)
        return (
            window["x"] + window["width"] + right - 3,
            window["y"] + window["height"] + bottom - 2,
        )

    def content_scrolls(self, nodes):
        """Whether the main window's content is taller than its view."""
        return any(
            n["role"] == "scroll bar" and n.get("showing") and n["extents"][3] > n["extents"][2]
            for n in nodes
        )

    def scroll_to_end(self, label):
        """Wheel the content down until nothing moves any more; return that tree."""
        before = None
        for attempt in range(9):
            nodes = self.nodes()
            places = [n.get("extents") for n in nodes]
            if places == before:
                return nodes
            before = places
            x, y = center(self.find("scroll bar", nodes=nodes, showing=True))
            self.act("scroll", f"{label}-scroll-{attempt}", x=x, y=y, steps=10)
        raise Failure("vertical scrolling did not reach the end of the content")

    def status_strip(self, nodes):
        """Where the two status texts are: on screen, below the scrolling content."""
        _, y, _, height = self.find("scroll bar", nodes=nodes, showing=True)["extents"]
        places = []
        for name in (STATUS, DAEMON):
            node = self.shown("text", name, nodes)
            if node is None:
                raise Failure(f"{name!r} is not visible in the status strip")
            check(node["extents"][1] >= y + height, f"{name!r} is inside the scrolling content")
            places.append(node["extents"])
        return places

    def case_layout(self):
        self.focus(EDITOR, "layout-start")
        self.key("ctrl+1", "layout-top")
        self.key("ctrl+minus", "layout-small")
        check(
            self.text("Save / reload outcome") == "Text size 90 %.", "Ctrl+Minus did not reach 90 %"
        )
        check(self.framed_on_screen(self.window(EDITOR)), "90 % left the frame outside the desktop")
        self.key("ctrl+0", "layout-default")
        self.key("ctrl+plus", "layout-size-accepted")
        check(
            self.text("Save / reload outcome") == "Text size 115 %.",
            "Ctrl+Plus did not step from 100 % to 115 %",
        )
        editor = self.window(EDITOR)
        width, height = self.shot["screen"]
        check(
            0 <= editor["x"] <= width - editor["width"]
            and 0 <= editor["y"] <= height - editor["height"],
            f"zoom left the editor outside the desktop: {editor}",
        )
        self.key("ctrl+0", "layout-size-reset")
        # Leave room for both the resize grip and its destination on Xvfb.
        # The actual drags, not set_geometry, must reach the advertised limits.
        self.act(
            "set_geometry",
            "layout-ready",
            window=self.window(EDITOR)["id"],
            x=20,
            y=25,
            width=1170,
            height=760,
        )
        start = self.window(EDITOR)
        x, y = self.corner(start)
        self.act("drag", "layout-larger", x=x, y=y, to_x=x + 120, to_y=y + 80)
        grown = self.window(EDITOR)
        check(
            grown["width"] >= start["width"] + 60 and grown["height"] >= start["height"] + 40,
            f"corner drag did not grow the window: {start} -> {grown}",
        )
        x, y = self.corner(grown)
        self.act("drag", "layout-minimum", x=x, y=y, to_x=x - 900, to_y=y - 700)
        shrunk = self.editor_size()
        minimum = start.get("minimum")
        check(
            minimum and all(m >= floor - 1 for m, floor in zip(minimum, MINIMUM, strict=True)),
            f"missing or undersized WM minimum: {minimum}",
        )
        check(
            all(abs(a - b) <= 1 for a, b in zip(shrunk, minimum, strict=True)),
            f"window not clamped to its scaled minimum: {shrunk} vs {minimum}",
        )
        nodes = self.nodes()
        bars = [n["extents"] for n in nodes if n["role"] == "scroll bar" and n.get("showing")]
        check(
            len(bars) == 1 and bars[0][3] > bars[0][2],
            f"expected vertical scrolling without horizontal overflow: {bars}",
        )
        # Profile name is near the top of the content and Show text near its end.
        strip = self.status_strip(nodes)
        check(
            self.shown("entry", "Profile name", nodes)
            and not self.shown("check box", "Show text", nodes),
            "expected the content to start at the profile and end below the minimum viewport",
        )
        end = self.scroll_to_end("layout")
        check(
            self.shown("check box", "Show text", end)
            and not self.shown("entry", "Profile name", end),
            "scrolling did not move the content from the profile to the overlay bar",
        )
        check(self.status_strip(end) == strip, "the status strip moved with the content")
        self.key("ctrl+1", "layout-return")
        self.until(
            lambda n: any(
                item["role"] == "entry"
                and item["name"] == "Profile name"
                and item.get("showing")
                and item.get("focused")
                for item in n
            ),
            "Ctrl+1 did not reveal the profile after scrolling",
        )
        check(self.status_strip(self.nodes()) == strip, "the status strip moved on the way back")
        x, y = self.corner(self.window(EDITOR))
        self.act(
            "drag",
            "layout-restored",
            x=x,
            y=y,
            to_x=x + start["width"] - shrunk[0],
            to_y=y + start["height"] - shrunk[1],
        )
        editor = self.window(EDITOR)
        self.act("click", "layout-maximized", x=editor["x"] + 300, y=editor["y"] - 10, count=2)
        maximized = self.editor_size()
        width, height = self.shot["screen"]
        check(
            maximized[0] >= width - 10 and maximized[1] >= height - 60,
            f"title-bar double-click did not maximize: {maximized}",
        )
        editor = self.window(EDITOR)
        self.act("click", "layout-unmaximized", x=editor["x"] + 300, y=editor["y"] - 10, count=2)
        restored = self.editor_size()
        check(restored[0] < maximized[0], f"second double-click did not restore: {restored}")
        self.key("ctrl+plus", "layout-scaled")
        scaled = self.editor_size()
        check(
            scaled[0] > restored[0] and scaled[1] > restored[1],
            f"Ctrl+Plus did not scale: {scaled}",
        )
        self.key("ctrl+0", "layout-unscaled")
        unscaled = self.editor_size()
        check(
            all(abs(a - b) <= 2 for a, b in zip(unscaled, restored, strict=True)),
            f"Ctrl+0 did not restore the scale: {unscaled}",
        )
        return (
            f"{start['width']}x{start['height']} -> {grown['width']}x{grown['height']} -> "
            f"{shrunk[0]}x{shrunk[1]}, scrolled above a fixed status strip; "
            f"maximized {maximized[0]}x{maximized[1]}; scaled {scaled[0]}x{scaled[1]} and back"
        )

    def refresh_daemon(self, label):
        self.open_runtime_diagnostics(label)
        status = self.diagnostics_text(self.nodes())
        self.press("Close", label + "-close")
        self.until(lambda n: not self.diagnostics_text(n), "Diagnostics did not close")
        return status

    def case_daemon_reconnect(self):
        self.focus(EDITOR, "reconnect-focused")
        self.request("daemon_stop")
        self.capture("daemon-stopped")
        offline = self.until(
            lambda n: self.refresh_daemon("daemon-refresh-down").startswith("No snapshot yet."),
            "stopped LayerD was not reported",
            seconds=8,
        )
        del offline
        # The snapshot also brings the main window's strip up to date.
        self.until(
            lambda n: "not running" in self.find("text", DAEMON, n).get("text", ""),
            "the status strip kept the stopped LayerD",
        )
        self.key("ctrl+2", "reconnect-cooldowns")
        self.type_into("spin button", "Duration (seconds)", "4.5", "offline-typed")
        outcome = self.save("saved-offline")
        entry, daemon = self.profile()
        check(
            (entry["json"] or {})["cooldowns"][0]["durationMs"] == 4500, "offline save not durable"
        )
        check(
            not daemon["reachable"] and "not running" in outcome,
            f"offline Save did not report the disconnected daemon: {outcome!r}",
        )
        self.request("daemon_start")
        self.capture("daemon-started")
        status = self.refresh_daemon("daemon-refresh-up")
        check("Capabilities:" in status and "LayerD" in status, f"restart not reported: {status!r}")
        self.until(
            lambda n: (
                (t := self.find("text", DAEMON, n).get("text", "")) and "not running" not in t
            ),
            "the status strip missed the restarted LayerD",
        )
        self.key("ctrl+2", "online-cooldowns")
        self.type_into("spin button", "Duration (seconds)", "5", "online-typed")
        online = self.save("saved-online")
        check("acknowledged" in online, f"reconnected Save not acknowledged: {online!r}")
        self.base_hash = self.profile()[0]["sha256"]
        return f"offline outcome {outcome!r}; after restart {online!r}"

    def case_store_failure_visible(self):
        self.request("block_profile", file=PROFILE)
        try:
            self.capture("store-blocked")
            self.key("ctrl+1", "failure-profile-page")
            self.type_into("entry", "Profile name", "Unsaved", "failure-typed")
            outcome = self.save("save-failure")
            check(outcome.startswith("Not saved"), f"Save failure not reported: {outcome!r}")
            entry, _ = self.profile()
            check(entry["kind"] == "directory", "store replaced the blocking directory")
        finally:
            self.request("restore_profile", file=PROFILE)
        entry, _ = self.profile()
        check(entry["sha256"] == self.base_hash, "original profile bytes changed")
        return f"save refused visibly ({outcome!r}); original profile restored byte-identical"


def main():
    parser = argparse.ArgumentParser(description="Scripted LayerE editor walkthrough")
    parser.add_argument("--session", required=True)
    parser.add_argument("--out", required=True, type=Path)
    args = parser.parse_args()
    walk = Walk(args.session)
    walk.show_advanced()
    cases, failed = [], None
    for name in EXPECTED:
        record = {"id": name, "required": True, "expected": EXPECTED[name]}
        if failed:
            record.update(status="blocked", observed=f"not run after {failed} failed")
            cases.append(record)
            continue
        first, started = len(walk.shots), time.monotonic()
        try:
            observed = getattr(walk, "case_" + name.replace("-", "_"))()
            record.update(status="pass", observed=observed)
        except Exception as error:  # noqa: BLE001 -- every failure is recorded
            record.update(status="fail", observed=f"{type(error).__name__}: {error}")
            failed = name
        record.update(seconds=round(time.monotonic() - started, 3), screenshots=walk.shots[first:])
        cases.append(record)
        print(f"{record['status']}: {name} — {record['observed']}", flush=True)
    report = {"cases": cases, "deferred": DEFERRED, "notes": walk.notes, "pass": failed is None}
    (args.out / "cases.json").write_text(json.dumps(report, indent=2, ensure_ascii=False) + "\n")
    return 0 if failed is None else 1


if __name__ == "__main__":
    sys.exit(main())
