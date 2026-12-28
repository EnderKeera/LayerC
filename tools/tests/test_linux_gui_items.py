"""Pure typed-item walkthrough recipe/selection tests; no display/store access."""

import re
import sys
import unittest
from copy import deepcopy
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import Mock, call

sys.path.insert(0, str(Path(__file__).parents[1] / "linux-gui"))
from automation_walkthrough import EXPECTED as AUTOMATION_EXPECTED  # noqa: E402
from cases import EXPECTED as ALL_EXPECTED  # noqa: E402
from items_walkthrough import (  # noqa: E402
    COUNT,
    EXPECTED,
    FLAG,
    ITEM_KINDS,
    ItemsWalk,
    ordered_rows,
    probe_graph,
)
from visual_walkthrough import EXPECTED as VISUAL_EXPECTED  # noqa: E402
from walkthrough import Walk  # noqa: E402


class ItemProbeRecipeTests(unittest.TestCase):
    def original(self):
        return {
            "schemaVersion": 1,
            "profileId": "fixture",
            "variables": [{"id": "old", "type": "bool", "persistent": True, "default": False}],
            "automations": [{"id": "original", "name": "Original", "enabled": True, "rules": []}],
        }

    def test_probe_is_independent_and_keeps_original_declared_variables(self):
        original = self.original()
        frozen = deepcopy(original)
        result = probe_graph(original, "dash", "keyboard:e")
        self.assertEqual(original, frozen)
        self.assertEqual(result["schemaVersion"], 1)
        self.assertEqual(result["profileId"], "fixture")
        self.assertEqual(result["variables"][0], original["variables"][0])
        result["variables"][0]["default"] = True
        self.assertEqual(original, frozen)

    def test_probe_uses_parser_wire_types_and_exact_state_transition(self):
        result = probe_graph(self.original(), "dash", "keyboard:e")
        declared = {row["id"]: row for row in result["variables"]}
        self.assertEqual(
            declared[COUNT], {"id": COUNT, "type": "int", "persistent": False, "default": 3}
        )
        self.assertEqual(
            declared[FLAG], {"id": FLAG, "type": "bool", "persistent": False, "default": True}
        )
        self.assertEqual(len(result["automations"]), 1)
        rule = result["automations"][0]["rules"][0]
        self.assertEqual(rule["event"], "inputPressed")
        self.assertEqual(rule["source"], "keyboard:e")
        self.assertEqual(rule["condition"], {"op": "literal", "valueType": "bool", "value": True})
        self.assertEqual(
            rule["actions"],
            [
                {
                    "type": "setVariable",
                    "target": COUNT,
                    "value": {"op": "literal", "valueType": "int", "value": 7},
                },
                {
                    "type": "setVariable",
                    "target": FLAG,
                    "value": {"op": "literal", "valueType": "bool", "value": False},
                },
                {"type": "triggerCooldown", "target": "dash"},
            ],
        )

    def test_probe_refuses_collisions_instead_of_rebinding_existing_variables(self):
        for reserved in (COUNT, FLAG):
            with self.subTest(reserved=reserved):
                original = self.original()
                original["variables"].append({"id": reserved, "type": "int", "default": 0})
                frozen = deepcopy(original)
                with self.assertRaisesRegex(AssertionError, "already exist"):
                    probe_graph(original, "dash", "keyboard:e")
                self.assertEqual(original, frozen)


class OrderedItemSelectionTests(unittest.TestCase):
    def test_only_rows_in_the_named_list_are_returned(self):
        nodes = [
            {"role": "list", "name": "Profiles", "depth": 2},
            {"role": "list item", "name": "Not an item", "depth": 3},
            {"role": "list", "name": "Panel items (ordered)", "depth": 2},
            {"role": "list item", "name": "Cooldown", "depth": 3},
            {"role": "list item", "name": "@future literal", "depth": 3},
            {"role": "list", "name": "Automations", "depth": 2},
            {"role": "list item", "name": "Not an item either", "depth": 3},
        ]
        self.assertEqual(
            [row["name"] for row in ordered_rows(nodes)], ["Cooldown", "@future literal"]
        )

    def test_missing_or_ambiguous_item_lists_fail_visibly(self):
        with self.assertRaisesRegex(AssertionError, "missing or ambiguous"):
            ordered_rows([])
        node = {"role": "list", "name": "Panel items (ordered)", "depth": 2}
        with self.assertRaisesRegex(AssertionError, "missing or ambiguous"):
            ordered_rows([node, dict(node)])


class ItemControlContractTests(unittest.TestCase):
    def test_simulator_requires_seed_then_matching_input_and_both_values(self):
        walk = Mock()
        walk.notes = {"automation-source": "keyboard:18"}
        seed = (
            f"Events: 1/2    Timers: 0\nVariables: {COUNT}=3; {FLAG}=true;\n"
            "Last step: sessionStarted\nAssertions: FAIL"
        )
        result = (
            f"Events: 2/2    Timers: 0\nVariables: {COUNT}=7; {FLAG}=false;\n"
            "Last step: inputPressed keyboard:18\nAssertions: PASS"
        )

        def step(first, second):
            walk.find.side_effect = [None, {"text": first}, None, {"text": second}]
            ItemsWalk.items_step_probe(walk)

        step(seed, result)
        self.assertEqual(walk.click.call_count, 2)
        for invalid in (
            result.replace("2/2", "2/3"),
            result.replace("18", "19"),
            result.replace("=7", "=3"),
            result.replace("false", "true"),
            result.replace("PASS", "FAIL"),
        ):
            with self.subTest(invalid=invalid), self.assertRaises(AssertionError):
                step(seed, invalid)
        with self.assertRaises(AssertionError):
            step(result, result)

    def test_first_row_selection_after_save_reveals_the_list_before_clicking(self):
        for name, shortcut in (("Cooldowns", "ctrl+2"), ("Panels", "ctrl+4")):
            with self.subTest(name=name):
                walk = Mock()
                if name == "Cooldowns":
                    ItemsWalk.items_duration(walk, "2.5", "field")
                    label = "field-cooldowns"
                else:
                    ItemsWalk.items_panels_page(walk, "field")
                    label = "field"
                walk.assert_has_calls(
                    [
                        call.key("ctrl+1", "field-top"),
                        call.key(shortcut, label),
                        call.find("list", name, showing=True),
                        call.click(walk.find.return_value, "field-list"),
                        call.key("Home", "field-first"),
                    ]
                )

    def test_item_buttons_are_scrolled_into_view_before_the_click(self):
        for scrolls in (False, True):
            with self.subTest(scrolls=scrolls):
                walk = Mock()
                walk.content_scrolls.return_value = scrolls
                ItemsWalk.items_button(walk, "Move up", "up")
                self.assertEqual(walk.scroll_to_end.called, scrolls)
                nodes = (walk.scroll_to_end if scrolls else walk.nodes).return_value
                walk.find.assert_called_once_with("button", "Move up", nodes, showing=True)
                walk.click.assert_called_once_with(walk.find.return_value, "up")

    def test_source_selection_uses_the_native_em_dash_label(self):
        selected = []
        walk = SimpleNamespace(
            choice_items=lambda name: (
                None,
                [{"name": "[1] Other — other"}, {"name": "[2] Count — typed_items_count"}],
            ),
            automation_choice=lambda *args: selected.append(args),
        )
        ItemsWalk.items_choose_source(walk, COUNT, "source")
        self.assertEqual(selected, [("Source", 1, "source")])
        walk.choice_items = lambda name: (None, [{"name": "[1] typed_items_count"}])
        selected.clear()
        ItemsWalk.items_choose_source(walk, COUNT, "bare")
        self.assertEqual(selected, [("Source", 0, "bare")])
        walk.choice_items = lambda name: (
            None,
            [
                {"name": "[1] Count — typed_items_count"},
                {"name": "[2] Duplicate — typed_items_count"},
            ],
        )
        with self.assertRaisesRegex(AssertionError, "missing/ambiguous"):
            ItemsWalk.items_choose_source(walk, COUNT, "ambiguous")

    def test_kind_positions_match_the_item_dialog(self):
        root = Path(__file__).parents[2]
        source = (root / "src/editor/fltk/panel_item_dialog.cpp").read_text(encoding="utf-8")
        rows = "|".join(re.findall(r'kind_->add\("([^"]+)"\)', source)).split("|")
        labels = {
            "cooldown": "Cooldown",
            "automation_timer": "Automation timer",
            "active_timer": "Active-duration timer",
            "counter": "Counter",
            "indicator": "Indicator",
            "input": "Key or button",
            "preset": "Timer preset",
        }
        self.assertEqual(
            {labels[kind]: at for kind, at in ITEM_KINDS.items()},
            {label: at for at, label in enumerate(rows)},
        )

    def test_semantic_kinds_select_their_row_in_the_item_dialog(self):
        calls = []
        for kind, index in (("counter", 3), ("indicator", 4), ("active_timer", 2), ("preset", 6)):
            with self.subTest(kind=kind):
                calls.clear()
                walk = SimpleNamespace(
                    items_button=lambda *args: calls.append(("button", *args)),
                    automation_choice=lambda *args: calls.append(("choice", *args)),
                    items_choose_source=lambda *args: calls.append(("source", *args)),
                )
                ItemsWalk.items_open(walk, kind, "source-id", "add")
                self.assertEqual(
                    calls,
                    [
                        ("button", "Add item...", "add-open"),
                        ("choice", "Item type", index, "add-kind"),
                        ("source", "source-id", "add-source"),
                    ],
                )


class ItemManifestTests(unittest.TestCase):
    def test_cases_are_declared_once_in_their_required_execution_order(self):
        keys = list(ALL_EXPECTED)
        item_keys = list(EXPECTED)
        self.assertEqual(len(item_keys), 3)
        self.assertEqual([key for key in keys if key in EXPECTED], item_keys)
        self.assertLess(
            max(keys.index(key) for key in AUTOMATION_EXPECTED),
            min(keys.index(key) for key in EXPECTED),
        )
        self.assertLess(
            max(keys.index(key) for key in EXPECTED),
            min(keys.index(key) for key in VISUAL_EXPECTED),
        )

    def test_every_new_required_case_has_a_real_runner_method(self):
        for case_id in EXPECTED:
            with self.subTest(case_id=case_id):
                self.assertTrue(callable(getattr(Walk, "case_" + case_id.replace("-", "_"), None)))


if __name__ == "__main__":
    unittest.main()
