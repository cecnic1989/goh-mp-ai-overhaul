"""Static checks for the optional companion file mod built by filemod/build_filemod.ps1.

The build needs Windows PowerShell and an installed game, so the suite skips elsewhere. Set GOH_GAME_DIR to
the game folder ("Call to Arms - Gates of Hell") when it is not in the default Steam library.
"""

import difflib
import os
import re
import subprocess
import tempfile
import unittest
import zipfile
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
SCRIPT = REPO / "filemod" / "build_filemod.ps1"
DEFAULT_GAME = Path(r"C:\Program Files (x86)\Steam\steamapps\common\Call to Arms - Gates of Hell")
GAME = Path(os.environ.get("GOH_GAME_DIR", DEFAULT_GAME))
BUTTONS = {"defend_position": "2 2", "recon_area": "1 1"}   # action: slot


def vanilla(pak, entry):
    with zipfile.ZipFile(GAME / "resource" / pak) as z:
        return z.read(entry).decode("latin-1")


def strip_comments(text):
    return re.sub(r";[^\r\n]*", "", text)


@unittest.skipUnless(os.name == "nt" and (GAME / "resource" / "gamelogic.pak").is_file(), "needs Windows and the game")
class FileModTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.tmp.cleanup)   # also runs when the build below fails
        cls.out = Path(cls.tmp.name) / "goh_ai_defend_ui"
        cls.out.mkdir()
        done = subprocess.run(
            ["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", str(SCRIPT),
             "-Out", str(cls.out), "-GameDir", str(GAME)],
            capture_output=True, text=True, timeout=300,
        )
        if done.returncode != 0:
            raise AssertionError(f"build_filemod.ps1 failed:\n{done.stdout}\n{done.stderr}")
        cls.res = cls.out / "resource"

    def read(self, rel):
        return (self.res / rel).read_bytes().decode("latin-1")

    def assert_only_adds(self, vanilla_text, built_text, expected_added):
        """The override must be the vanilla file with lines inserted: nothing removed or altered."""
        old, new = vanilla_text.splitlines(), built_text.splitlines()
        diff = list(difflib.ndiff(old, new))
        removed = [line[2:] for line in diff if line.startswith("- ")]
        added = [line[2:] for line in diff if line.startswith("+ ")]
        self.assertEqual(removed, [], "vanilla lines were removed or changed")
        self.assertEqual(len(added), expected_added, added)

    def test_mod_info(self):
        info = (self.out / "mod.info").read_text(encoding="latin-1")
        self.assertRegex(info, r'\{name "[^"]+"\}')
        self.assertEqual(info.count("{"), info.count("}"))

    def test_action_is_a_plain_button(self):
        for action in BUTTONS:
            text = strip_comments(self.read(f"interface/action/{action}.set"))
            # NotifySelect: without it a press only arms the action and the DLL is never told.
            self.assertIn("{NotifySelect}", text)
            self.assertIn(f'{{button "{action}"}}', text)
            self.assertIn(f'{{Key "actions/{action}"}}', text)
            # Nothing is placed and nothing runs in the game itself: an {instant} list would run for a
            # lone man only, and an unknown instruction name crashes the parser.
            for word in ("Entity", "Cursor", "instant", "Instructions", "item"):
                self.assertNotIn("{" + word, text)
            self.assertEqual(text.count("{"), text.count("}"))
            # The DLL knows the action by its name, which is the file's name.
            module = (REPO / "mods" / f"{action}_module.hpp").read_text(encoding="utf-8")
            self.assertIn(f'action_name[] = "{action}"', module)

    def test_action_name_is_new(self):
        with zipfile.ZipFile(GAME / "resource" / "interface" / "interface.pak") as z:
            names = {Path(n).stem.lower() for n in z.namelist() if n.startswith("action/")}
        for action in BUTTONS:
            self.assertNotIn(action, names)
            self.assertNotIn(f"name({action})", strip_comments(vanilla("interface/interface.pak", "action/fortify.set")))

    def test_no_vanilla_action_file_is_replaced(self):
        self.assertEqual(sorted(p.name for p in (self.res / "interface/action").iterdir()),
                         sorted(f"{action}.set" for action in BUTTONS))

    def test_panel_buttons_use_slots_free_for_infantry(self):
        base = vanilla("gamelogic.pak", "set/panel_control/right_special.set")
        built = self.read("set/panel_control/right_special.set")
        self.assert_only_adds(base, built, expected_added=4 * len(BUTTONS))
        blocks = re.findall(r"\{(\w+)\s*\{(.*?)\}\s*(?:\{(.*?)\}\s*)?\}", strip_comments(base.split("{panel_control", 1)[1]))
        for action, slot in BUTTONS.items():
            # No vanilla button in this slot may be shown for infantry.
            for name, first, second in blocks:
                if f"position {slot}" in (first, second):
                    condition = first if first.startswith("condition") else second
                    self.assertRegex(condition, r"vehicle|tank|cannon|tractor", f"{name} now shares slot {slot} with infantry")
            block = re.search(rf"\{{{action}\b(.*?)\n\t\}}", strip_comments(built), re.S)
            self.assertIsNotNone(block, f"button block for {action} missing")
            self.assertIn(f"{{position {slot}}}", block[1])
            self.assertIn('{condition "human disabled"}', block[1])
        clean = strip_comments(built)
        self.assertEqual(clean.count("{"), clean.count("}"))

    def test_parked_marker_sources_are_kept(self):
        parked = REPO / "filemod" / "src" / "area_marker"
        zone = strip_comments((parked / "defend_zone.def").read_text(encoding="latin-1"))
        # The DLL side (mods/area_marker.hpp) reads the drag from this volume: box_side.
        self.assertIn("{Box 4 200 200}", zone)
        self.assertNotIn("medic_tent", zone)
        marker = (REPO / "mods" / "area_marker.hpp").read_text(encoding="utf-8")
        self.assertIn("box_side = 200.f", marker)
        self.assertIn("ring_metres = 5.f", marker)
        self.assertIn("{ScaleFromSize 5}", strip_comments((parked / "fortify.append.set").read_text(encoding="latin-1")))

    def test_icons_follow_the_button_name(self):
        icons = sorted(p.name for p in (self.res / "interface/scene/panel_control").glob("*.tga"))
        self.assertEqual(icons, sorted(f"{action}_{n:02d}.tga" for action in BUTTONS for n in range(4)))
        with zipfile.ZipFile(GAME / "resource" / "interface" / "scene.pak") as z:
            vanilla_icons = {Path(n).name for n in z.namelist() if n.startswith("scene/panel_control/")}
        self.assertFalse(vanilla_icons & set(icons), "icon names collide with vanilla icons")

    def test_nothing_else_is_shipped(self):
        shipped = sorted(p.relative_to(self.res).as_posix() for p in self.res.rglob("*") if p.is_file())
        self.assertEqual(len(shipped), 1 + 5 * len(BUTTONS), shipped)


if __name__ == "__main__":
    unittest.main()
