"""Target selection regressions; no display, process or store access."""

import sys
import unittest
from pathlib import Path
from typing import Any

sys.path.insert(0, str(Path(__file__).parents[1] / "linux-gui"))
from parity_walkthrough import IMPORT, reviewed_destinations  # noqa: E402
from tools_walkthrough import TASKS, placement_frame  # noqa: E402
from walkthrough import DAEMON, STATUS, Failure, Walk  # noqa: E402


class ProfileRows(Walk):
    def __init__(self, labels: list[str]) -> None:
        self.tree = [{"role": "list", "name": "Profiles", "depth": 2}]
        self.tree += [{"role": "list item", "name": label, "depth": 3} for label in labels]

    def nodes(self, tree: object = None) -> list[dict[str, Any]]:
        return self.tree

    def find(self, role: str, name: str, nodes: object = None) -> dict[str, Any]:
        return self.tree[0]


class FixtureRows(ProfileRows):
    def __init__(self, ids: list[str]) -> None:
        super().__init__(["Fixture  —  game"] * len(ids))
        self.ids, self.visited = ids, []
        self.current = -1

    def profile(self, name: str = "fixture.json") -> tuple[dict[str, Any], None]:
        return {"json": {"name": "Fixture", "id": "original"}}, None

    def row(self, index: int, label: str) -> None:
        self.current = index
        self.visited.append(index)

    def text(self, name: str, role: str = "text") -> str:
        if name != "Profile ID (read-only)":
            raise AssertionError("selection must verify identity, not the display name")
        return self.ids[self.current]


class WalkthroughSelectionTests(unittest.TestCase):
    def test_copied_name_prefix_does_not_select_the_copy(self) -> None:
        rows = ProfileRows(["Fixture (copy)  —  game", "Fixture  —  game"])
        self.assertEqual(rows.row_of("Fixture"), 1)
        self.assertEqual(rows.row_of("Fixture (copy)"), 0)

    def test_disabled_and_undecorated_names_are_exact(self) -> None:
        self.assertEqual(ProfileRows(["Other", "Fixture  (off)"]).row_of("Fixture"), 1)
        self.assertEqual(ProfileRows(["Fixture"]).row_of("Fixture"), 0)
        with self.assertRaises(Failure):
            ProfileRows(["Fixture copy", "Fixture (copy)  —  game"]).row_of("Fixture")

    def test_ambiguous_labels_fail_instead_of_guessing(self) -> None:
        with self.assertRaises(Failure):
            ProfileRows(["Fixture  —  first", "Fixture  —  second"]).row_of("Fixture")

    def test_clipped_list_with_no_visible_rows_is_revealed_once(self) -> None:
        class Clipped(ProfileRows):
            def key(self, combo: str, label: str) -> None:
                if combo != "ctrl+1" or self.tree[1]["showing"]:
                    raise AssertionError("unexpected navigation")
                self.tree[1]["showing"] = True

        rows = Clipped(["Fixture"])
        rows.tree[0]["showing"] = True  # Only the bottom outline remains.
        rows.tree[1]["showing"] = False
        self.assertEqual(rows.row_of("Fixture"), 0)
        self.assertTrue(rows.tree[1]["showing"])

    def test_other_lists_are_not_profile_candidates(self) -> None:
        rows = ProfileRows(["Fixture"])
        rows.tree += [
            {"role": "list", "name": "Other", "depth": 2},
            {"role": "list item", "name": "Fixture", "depth": 3},
        ]
        self.assertEqual(rows.row_of("Fixture"), 0)

    def test_same_name_copy_requires_the_original_id(self) -> None:
        rows = FixtureRows(["imported-copy", "original"])
        rows.select_fixture("select")
        self.assertEqual(rows.visited, [0, 1])
        with self.assertRaises(Failure):
            FixtureRows(["imported-copy"]).select_fixture("missing")


class TaskWindowTests(unittest.TestCase):
    def test_detected_tasks_uses_the_dialog_title_not_a_list_or_old_title(self) -> None:
        walk = ProfileRows([])
        self.assertTrue(walk.window_open(TASKS, [{"depth": 1, "name": "Detected tasks — LayerE"}]))
        self.assertFalse(
            walk.window_open(
                TASKS,
                [
                    {"depth": 1, "name": "Detected Tasks — LayerE"},
                    {"depth": 2, "name": "Detected tasks — LayerE"},
                    {"depth": 2, "name": "Detected tasks"},
                ],
            )
        )


class SameNameTests(unittest.TestCase):
    def test_a_control_is_looked_up_in_its_own_window(self) -> None:
        walk = ProfileRows([])
        main = {"role": "button", "name": "Position on window", "depth": 3}
        dialog = {"role": "button", "name": "Position on window", "depth": 2}
        nodes = [
            {"role": "frame", "name": "Fixture — LayerE", "depth": 1},
            main,
            {"role": "frame", "name": TASKS, "depth": 1},
            dialog,
        ]
        found = Walk.find(walk, "button", "Position on window", walk.in_window(TASKS, nodes))
        self.assertIs(found, dialog)
        with self.assertRaises(Failure):
            walk.in_window("Options", nodes)


class PlacementFrameTests(unittest.TestCase):
    # The Actual size bar below the frame is not a drag target.
    bounds = [1058, 233, 345, 160]
    game = {"width": 1100, "height": 650}

    def inspect(
        self, *, region: list[int], runs: bool = False, rgb: list[int] | None = None
    ) -> dict[str, Any]:
        if runs:
            if region == [1230, 233, 1, 160]:
                return {
                    "runs": [
                        [233, 246, "ffffff"],
                        [247, 247, "6e6e6e"],
                        [248, 301, "ffffff"],
                        [302, 302, "6e6e6e"],
                        [303, 336, "ffffff"],
                        [337, 378, "50bac8"],
                    ]
                }
            self.assertEqual(region, [1183, 247, 1, 146])
            return {"runs": [[247, 302, "6e6e6e"], [303, 336, "ffffff"]]}
        self.assertEqual(rgb, [110, 110, 110])
        self.assertIn(region, ([1058, 247, 345, 1], [1183, 302, 94, 1]))
        return {"count": 94, "meanX": 1229.5}

    def test_placement_uses_the_painted_frame_above_the_actual_size_bar(self) -> None:
        self.assertEqual(placement_frame(self.inspect, self.bounds, self.game), (1183, 247, 94, 56))

    def test_placement_refuses_a_missing_or_mismatched_frame(self) -> None:
        with self.assertRaisesRegex(AssertionError, "top edge"):
            placement_frame(lambda **_: {"runs": [[233, 392, "ffffff"]]}, self.bounds, self.game)
        with self.assertRaisesRegex(AssertionError, "aspect"):
            placement_frame(self.inspect, self.bounds, {"width": 400, "height": 300})


class ScrollingWindow(Walk):
    """A 500 px view of taller content above a strip that must not scroll."""

    def __init__(self, end: int = 300, strip_scrolls: bool = False) -> None:
        self.offset, self.end, self.strip_scrolls = 0, end, strip_scrolls
        self.strip_y, self.strip_showing = 530, True
        self.actions: list[tuple[str, str, dict[str, Any]]] = []
        self.menu: list[str] = []

    def nodes(self) -> list[dict[str, Any]]:
        def content(role: str, name: str, y: int) -> dict[str, Any]:
            top = 30 + y - self.offset
            return {
                "role": role,
                "name": name,
                "showing": 30 <= top < 530,
                "extents": [200, top, 100, 28],
            }

        strip = self.strip_y - (self.offset if self.strip_scrolls else 0)
        return [
            {"role": "scroll bar", "name": "", "showing": True, "extents": [860, 30, 14, 500]},
            content("entry", "Profile name", 40),
            content("check box", "Show text", 700),
            *(
                {
                    "role": "text",
                    "name": name,
                    "showing": self.strip_showing,
                    "text": name,
                    "extents": [x, strip, 400, 28],
                }
                for x, name in ((10, STATUS), (420, DAEMON))
            ),
        ]

    def act(self, op: str, label: str, **args: Any) -> None:
        self.actions.append((op, label, args))
        self.offset = min(self.end, self.offset + 20 * args["steps"])

    def menu_command(self, *args: str) -> None:
        self.menu.extend(args)


class StatusStripTests(unittest.TestCase):
    def test_the_content_reaches_its_end_while_the_strip_stays(self) -> None:
        walk = ScrollingWindow()
        strip = walk.status_strip(walk.nodes())
        end = walk.scroll_to_end("layout")
        self.assertEqual(walk.offset, walk.end)
        self.assertEqual(
            walk.actions[0], ("scroll", "layout-scroll-0", {"x": 867, "y": 280, "steps": 10})
        )
        self.assertIsNone(walk.shown("entry", "Profile name", end))
        self.assertIsNotNone(walk.shown("check box", "Show text", end))
        self.assertEqual(walk.status_strip(end), strip)

    def test_only_a_showing_vertical_bar_means_the_content_scrolls(self) -> None:
        walk = ScrollingWindow()
        bar = walk.nodes()[0]
        self.assertTrue(walk.content_scrolls([bar]))
        self.assertFalse(walk.content_scrolls([{**bar, "showing": False}]))
        self.assertFalse(walk.content_scrolls([{**bar, "extents": [200, 516, 660, 14]}]))
        self.assertFalse(walk.content_scrolls(walk.nodes()[1:]))

    def test_content_without_an_end_fails_after_bounded_scrolling(self) -> None:
        walk = ScrollingWindow(end=10**6)
        with self.assertRaisesRegex(Failure, "did not reach the end"):
            walk.scroll_to_end("layout")
        self.assertEqual(len(walk.actions), 9)

    def test_a_strip_that_scrolls_overlaps_or_hides_is_refused(self) -> None:
        scrolling = ScrollingWindow(strip_scrolls=True)
        scrolling.scroll_to_end("layout")
        overlapping = ScrollingWindow()
        overlapping.strip_y = 529
        for walk in (scrolling, overlapping):
            with self.assertRaisesRegex(Failure, "inside the scrolling content"):
                walk.status_strip(walk.nodes())
        hidden = ScrollingWindow()
        hidden.strip_showing = False
        with self.assertRaisesRegex(Failure, "not visible"):
            hidden.status_strip(hidden.nodes())

    def test_a_control_missing_from_the_snapshot_is_not_shown(self) -> None:
        self.assertIsNone(ScrollingWindow().shown("entry", "Profile name", []))

    def test_daemon_status_is_read_from_a_fresh_snapshot(self) -> None:
        class Snapshot(ScrollingWindow):
            def open_runtime_diagnostics(self, label: str) -> None:
                self.menu.append(label)

            def diagnostics_text(self, nodes: object) -> str:
                return "LayerD snapshot" if len(self.menu) == 1 else ""

            def press(self, name: str, label: str) -> None:
                self.menu.append(name)

        walk = Snapshot()
        self.assertEqual(walk.refresh_daemon("refresh"), "LayerD snapshot")
        self.assertEqual(walk.menu, ["refresh", "Close"])

    def test_only_a_visible_accessibility_fault_fails_startup(self) -> None:
        walk = ScrollingWindow()
        walk.no_accessibility_fault(walk.nodes())
        label = {"role": "label", "name": "Accessibility unavailable: no bus", "showing": False}
        walk.no_accessibility_fault([label])
        with self.assertRaisesRegex(Failure, "no bus"):
            walk.no_accessibility_fault([{**label, "showing": True}])


class PlacedEditor(Walk):
    """An editor that Ctrl+Shift+A moves between two places on a 1920x1000 screen."""

    def __init__(self, basic: dict[str, Any], advanced: dict[str, Any]) -> None:
        self.basic_editor = self.place(20, 20, 1400, 937)
        self.places, self.advanced = {False: basic, True: advanced}, True
        self.capture("start")

    @staticmethod
    def place(x: int, y: int, width: int, height: int) -> dict[str, Any]:
        return {
            "name": "LayerE",
            "x": x,
            "y": y,
            "width": width,
            "height": height,
            "frame": [1, 1, 20, 5],
        }

    def capture(self, name: str) -> dict[str, Any]:
        self.shot = {"screen": [1920, 1000], "windows": [self.places[self.advanced]]}
        return self.shot

    def key(self, combo: str, label: str) -> dict[str, Any]:
        self.advanced = not self.advanced
        return self.capture(label)

    def nodes(self) -> list[dict[str, Any]]:
        return [{"role": "button", "name": "Add mouse", "showing": True}] if self.advanced else []

    def until(self, predicate: Any, description: str, seconds: float = 0.0) -> Any:
        return super().until(predicate, description, seconds)

    def editor_settles(
        self, wanted: Any, description: str, label: str, attempts: int = 1
    ) -> dict[str, Any]:
        return super().editor_settles(wanted, description, label, attempts)


class AdvancedRoundTripTests(unittest.TestCase):
    basic, advanced = PlacedEditor.place(20, 20, 1400, 937), PlacedEditor.place(20, 20, 1400, 975)

    def test_a_window_that_grows_and_comes_back_passes(self) -> None:
        PlacedEditor(self.basic, self.advanced).advanced_round_trip("trip")

    def test_a_window_with_room_for_everything_keeps_its_size(self) -> None:
        PlacedEditor(self.basic, self.basic).advanced_round_trip("trip")

    def test_a_window_that_gets_shorter_fails(self) -> None:
        with self.assertRaisesRegex(Failure, "did not keep the window's height"):
            PlacedEditor(self.basic, PlacedEditor.place(20, 20, 1400, 900)).advanced_round_trip(
                "trip"
            )

    def test_controls_that_do_not_follow_the_setting_fail(self) -> None:
        for stuck, reason in ((True, "still shown"), (False, "not shown")):

            class StuckEditor(PlacedEditor):
                def nodes(self, showing: bool = stuck) -> list[dict[str, Any]]:
                    return [{"role": "button", "name": "Add mouse", "showing": showing}]

            with self.subTest(stuck=stuck), self.assertRaisesRegex(Failure, reason):
                StuckEditor(self.basic, self.basic).advanced_round_trip("trip")

    def test_old_geometry_can_arrive_before_each_resize(self) -> None:
        class SlowEditor(PlacedEditor):
            def editor_settles(
                self, wanted: Any, description: str, label: str, attempts: int = 2
            ) -> dict[str, Any]:
                self.stale = True
                return super().editor_settles(wanted, description, label, attempts)

            def capture(self, name: str) -> dict[str, Any]:
                shot = super().capture(name)
                if getattr(self, "stale", False):
                    shot["windows"] = [self.places[not self.advanced]]
                    self.stale = False
                return shot

        SlowEditor(self.basic, self.advanced).advanced_round_trip("slow")

    def test_a_title_bar_above_the_screen_fails(self) -> None:
        # The client area alone fits the screen exactly.
        with self.assertRaisesRegex(Failure, "title bar"):
            PlacedEditor(self.basic, PlacedEditor.place(20, 0, 1400, 1000)).advanced_round_trip(
                "trip"
            )

    def test_a_window_that_stays_tall_or_moves_fails(self) -> None:
        for left in (self.advanced, PlacedEditor.place(20, 45, 1400, 937)):
            with self.subTest(left=left), self.assertRaisesRegex(Failure, "did not give back"):
                PlacedEditor(left, self.advanced).advanced_round_trip("trip")

    def test_a_missing_frame_is_not_taken_for_a_visible_title_bar(self) -> None:
        with self.assertRaisesRegex(Failure, "no frame"):
            PlacedEditor(self.basic, {**self.advanced, "frame": None}).advanced_round_trip("trip")


class ExportSummaryTests(unittest.TestCase):
    def test_import_review_rows_are_destination_labels(self) -> None:
        dialog = (
            {"role": "dialog", "name": IMPORT},
            [
                {"role": "check box", "name": "First"},
                {"role": "label", "name": "first.json — copy"},
                {"role": "label", "name": "last.json — replace"},
                {"role": "button", "name": "Cancel"},
            ],
        )
        self.assertEqual(
            reviewed_destinations(dialog), ["first.json — copy", "last.json — replace"]
        )

    def test_other_dialogs_have_no_destinations(self) -> None:
        dialog = (
            {"role": "dialog", "name": "Delete profile — LayerE"},
            [
                {"role": "label", "name": "first.json — copy"},
            ],
        )
        self.assertEqual(reviewed_destinations(dialog), [])

    def test_no_summary_cannot_be_mistaken_for_two_profiles(self) -> None:
        self.assertEqual(reviewed_destinations(None), [])
        self.assertEqual(
            reviewed_destinations(({}, [{"role": "label", "name": "Existing profile collision."}])),
            [],
        )


if __name__ == "__main__":
    unittest.main()
