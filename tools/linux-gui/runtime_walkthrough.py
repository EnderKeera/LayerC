"""Runtime Diagnostics, Help and cooldown command cases: real X input only."""

import json
import re
from typing import Any

from automation_walkthrough import require

DIAGNOSTICS = "Runtime diagnostics"
EXPECTED = {
    "runtime-diagnostics": "Tools > Runtime diagnostics shows the authenticated LayerD snapshot "
    "(X11, capabilities, services, the fixture session) in Summary and Raw JSON; "
    "Refresh snapshot reports a stopped LayerD and its recovery; the open view stays idle.",
    "help-and-commands": "F1 lists the menu shortcuts, About names the version, F2 focuses the "
    "cooldown name for a saved, undoable rename, and Duplicate cooldown "
    "adds one copy with an unused key of its own that autosaves "
    "and undoes exactly.",
}


class RuntimeWalk:
    def open_runtime_diagnostics(self: Any, label):
        self.focus("LayerE", label + "-focused")
        self.key("alt+t", label + "-tools-menu")
        self.key("d", label + "-opened")  # Tools > Runtime &diagnostics...
        self.until(lambda n: self.diagnostics_text(n), "Runtime diagnostics did not open")

    def diagnostics_text(self: Any, nodes):
        return next(
            (
                node.get("text", "")
                for node in nodes
                if node["role"] == "text" and node["name"] == DIAGNOSTICS
            ),
            "",
        )

    def case_runtime_diagnostics(self: Any):
        self.open_runtime_diagnostics("diagnostics")
        connected = {
            "LayerD",
            "Connected",
            "and authenticated.",
            "Active profile",
            "Visual worker",
            "Last error",
        }

        def labels(nodes):
            return {node["name"] for node in nodes if node["role"] == "label"}

        text = self.until(
            lambda n: (
                (t := self.diagnostics_text(n))
                and "Capabilities:" in t
                and connected | {"fixture"} <= labels(n)
                and t
            ),
            "Runtime diagnostics did not expose the summary and detailed snapshot",
        )
        require(
            "X11: connected" in text
            and "Services:" in text
            and "\n  fixture on window 0x" in text
            and "automation: active" in text,
            f"diagnostics snapshot is incomplete: {text[:600]!r}",
        )
        version = re.search(r"^LayerD (\S+), diagnostics schema", text, re.MULTILINE)
        if version is None:
            raise AssertionError("diagnostics did not name the LayerD version")
        self.notes["version"] = version.group(1)
        self.window(DIAGNOSTICS)
        raw = self.find("radio button", "Raw JSON")
        require(raw["enabled"], "Raw JSON is enabled for a snapshot")
        self.click(raw, "diagnostics-raw")
        raw_text = self.until(
            lambda n: (t := self.diagnostics_text(n)).startswith("{") and t,
            "Raw JSON did not show the snapshot",
        )
        try:
            payload = json.loads(raw_text)
        except json.JSONDecodeError as error:
            raise AssertionError(f"Raw JSON is not a valid snapshot: {error}") from error
        sessions = payload.get("sessions") if isinstance(payload, dict) else None
        require(
            isinstance(sessions, list)
            and payload.get("schemaVersion")
            and any(isinstance(s, dict) and s.get("profileId") == "fixture" for s in sessions),
            "Raw JSON lost the schema version or the fixture session",
        )
        self.click(self.find("radio button", "Summary"), "diagnostics-summary")
        self.until(
            lambda n: self.diagnostics_text(n) == text, "Summary did not restore the same snapshot"
        )
        self.automation_resources("diagnostics-open")
        self.request("daemon_stop")
        try:
            self.capture("diagnostics-daemon-stopped")
            self.click(self.find("button", "Refresh snapshot"), "diagnostics-refresh-down")
            self.until(
                lambda n: (
                    self.diagnostics_text(n)
                    == "No snapshot yet.\nLayerD reports one while it runs."
                    and {"Not connected.", "Start LayerC to run LayerD, then refresh."} <= labels(n)
                    and any("not running" in name for name in labels(n))
                ),
                "a stopped LayerD did not expose the empty state and reason on Refresh",
            )
            require(
                not self.find("button", "Copy raw JSON")["enabled"]
                and not self.find("radio button", "Raw JSON")["enabled"],
                "without a snapshot the old JSON is not selectable or copyable",
            )
        finally:
            self.request("daemon_start")
        self.capture("diagnostics-daemon-started")
        # daemon_start returns only after the private control socket responds.
        self.click(self.find("button", "Refresh snapshot"), "diagnostics-refresh-up")
        self.until(
            lambda n: connected <= labels(n) and "Capabilities:" in self.diagnostics_text(n),
            "Refresh did not report the restarted LayerD",
        )
        self.click(self.find("button", "Close"), "diagnostics-closed")
        self.until(
            lambda n: not self.diagnostics_text(n), "Close left the diagnostics view exported"
        )
        self.capture("diagnostics-after-close")
        require(
            not any(w["name"].startswith(DIAGNOSTICS) for w in self.shot["windows"]),
            "Close left the diagnostics window open",
        )
        return f"{len(text.splitlines())} lines, original snapshot in both modes; stop, recovery and close"

    def case_help_and_commands(self: Any):
        self.focus("LayerE", "help-focused")
        self.key("F1", "help-shortcuts")
        names = {
            "Main window",
            "Text size",
            "In a list",
            "In a field or the preview",
            "F2, Rename",
            "Ctrl+0, Reset text size",
            "Ctrl+2, Focus cooldowns",
        }
        self.until(
            lambda nodes: names <= {row["name"] for row in nodes if row["role"] == "label"},
            "F1 did not expose the grouped shortcuts as complete rows",
        )
        self.press("OK", "help-shortcuts-closed")
        self.key("alt+h", "help-menu")
        self.key("Down", "help-menu-shortcuts")
        self.key("Down", "help-menu-about")
        self.key("Return", "about-opened")
        about = self.until(
            lambda n: (t := self.find("text", "About LayerE", n).get("text", "")) and t,
            "About did not open",
        )
        # About names the release, so a preview adds its suffix to LayerD's version.
        require(
            re.match(rf"LayerE {re.escape(self.notes['version'])}(-preview\.\d+)? ", about)
            and "never accesses the network" in about,
            f"About text is unexpected: {about!r}"[:300],
        )
        self.press("Close", "about-closed")
        self.select_fixture("rename-fixture")
        self.key("ctrl+2", "rename-cooldowns")
        original = self.profile()[0]["json"]
        self.key("F2", "rename-cooldown")
        self.until(
            lambda n: self.keyboard_focus("Cooldown name", n), "F2 did not focus the cooldown name"
        )
        self.key("ctrl+a", "rename-select-all")
        self.act("type", "rename-typed", text="Renamed ability")
        self.autosaved(
            "rename-saved",
            lambda: self.profile()[0]["json"]["cooldowns"][0]["name"] == "Renamed ability",
        )
        renamed = self.profile()[0]["json"]
        require(
            renamed["cooldowns"][0]["id"] == original["cooldowns"][0]["id"]
            and renamed["bindings"] == original["bindings"],
            "renaming changed the cooldown identity or its bindings",
        )
        self.key("alt+e", "rename-edit-menu")
        self.key("Down", "rename-edit-undo")
        self.key("Return", "rename-undone")
        self.autosaved("rename-undo-saved", lambda: self.profile()[0]["json"] == original)
        self.key("ctrl+1", "rename-profile-page")
        self.key("F2", "rename-profile")
        self.until(
            lambda n: self.keyboard_focus("Profile name", n), "F2 did not focus the profile name"
        )
        snapshot = self.profile()[0]["json"]
        before = snapshot["cooldowns"]
        self.key("ctrl+2", "duplicate-cooldowns")
        self.menu_command("alt+e", "Duplicate cooldown", "c", "cooldown-duplicated")
        copy_name = before[0]["name"] + " copy"
        self.autosaved(
            "cooldown-duplicate-saved",
            lambda: [c["name"] for c in self.profile()[0]["json"]["cooldowns"]][-1] == copy_name,
        )
        saved = self.profile()[0]["json"]
        copy = saved["cooldowns"][-1]
        timing = ("durationMs", "maxCharges", "retrigger", "recovery")
        used = {
            token["code"]
            for binding in snapshot["bindings"]
            for token in binding["chord"]
            if token["device"] == "keyboard"
        }
        added = saved["bindings"][len(snapshot["bindings"]) :]
        chord = added[0]["chord"] if len(added) == 1 else []
        require(
            len(saved["cooldowns"]) == len(before) + 1
            and saved["cooldowns"][:-1] == before
            and copy["id"] not in {c["id"] for c in before}
            and all(copy.get(key) == before[0].get(key) for key in timing)
            and saved["bindings"][: len(snapshot["bindings"])] == snapshot["bindings"]
            and len(chord) == 1
            and added[0]["cooldownId"] == copy["id"]
            and chord[0]["device"] == "keyboard"
            and chord[0]["code"] not in used,
            f"the duplicate is not one fresh timing copy with an unused key: {copy!r} {added!r}",
        )
        # Edit > Undo, so no focused text field can take the keystroke.
        self.key("alt+e", "cooldown-edit-menu")
        self.key("Down", "cooldown-edit-undo")
        self.key("Return", "cooldown-duplicate-undone")
        self.autosaved("cooldown-undo-saved", lambda: self.profile()[0]["json"] == snapshot)
        self.base_hash = self.profile()[0]["sha256"]  # only after the exact restoration
        return f"shortcuts and About shown; F2 focus on both pages; {copy_name!r} saved and undone"
