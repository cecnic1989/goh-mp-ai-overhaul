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
BUTTONS = {"defend_line": ("defend_line", "1 1"), "defend_around": ("defend_zone", "2 2")}   # action: entity, slot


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

    def test_action_appended_to_vanilla(self):
        base = vanilla("interface/interface.pak", "action/fortify.set")
        built = self.read("interface/action/fortify.set")
        self.assertTrue(built.startswith(base), "fortify.set must start with the unmodified vanilla file")
        tail = strip_comments(built[len(base):])
        for action, (entity, _) in BUTTONS.items():
            self.assertRegex(tail, rf'\("defend_marker"\s+name\({action}\)\s+entity\({entity}\)')
        self.assertIn('{Entity "%entity"}', tail)   # the marker is its own cursor preview
        self.assertIn('{Key "actions/%name"}', tail)
        self.assertIn("{AbleRotate}", tail)
        # The marker's own +X then points along the drag: the DLL and the line mesh both rely on it.
        self.assertIn("{Rotation %rotation}", tail)
        self.assertIn('{install "%entity" %rotation}', tail)
        self.assertEqual(len(re.findall(r"rotation\(-90\.0\)", tail)), len(BUTTONS))
        # The DLL turns the marker's scale back into metres: drag_metres() in the module must agree.
        self.assertIn("{ScaleFromSize %metres}", tail)
        hpp = (REPO / "mods/defend_position_module.hpp").read_text("utf-8")
        line_m, around_m = re.search(r"line_metres = (\d+)\.f, around_metres = (\d+)\.f;", hpp).groups()
        self.assertRegex(tail, rf"name\(defend_line\).*metres\({line_m}\)")
        self.assertRegex(tail, rf"name\(defend_around\).*metres\({around_m}\)")
        # 1 m is 20 units: the line mesh at scale 1 is as long as one unit of scale
        self.assertIn(f"[single]$Length = {int(line_m) * 20},", (REPO / "filemod/make_line.ps1").read_text("utf-8"))
        self.assertNotIn("HideLdragArrow", tail, "the drag arrow is how the player sets a facing")
        for a, b in ("{}", "()"):
            self.assertEqual(tail.count(a), tail.count(b), f"unbalanced {a}{b} in the appended action")

    def test_action_name_is_new(self):
        base = strip_comments(vanilla("interface/interface.pak", "action/fortify.set"))
        for action in BUTTONS:
            self.assertNotIn(f"name({action})", base)
        self.assertNotIn('"defend_marker"', base)

    def test_panel_buttons_use_slots_free_for_infantry(self):
        base = vanilla("gamelogic.pak", "set/panel_control/right_special.set")
        built = self.read("set/panel_control/right_special.set")
        self.assert_only_adds(base, built, expected_added=4 * len(BUTTONS))
        blocks = re.findall(r"\{(\w+)\s*\{(.*?)\}\s*(?:\{(.*?)\}\s*)?\}", strip_comments(base.split("{panel_control", 1)[1]))
        for action, (_, slot) in BUTTONS.items():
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

    def test_ability_added_once_to_basic_preset(self):
        base = vanilla("gamelogic.pak", "set/breed/presets/perks/skills.inc")
        built = self.read("set/breed/presets/perks/skills.inc")
        self.assert_only_adds(base, built, expected_added=len(BUTTONS))
        preset = re.search(r'\(define "fortification"(.*?)\n\)', built, re.S)
        self.assertIsNotNone(preset)
        for action in BUTTONS:
            self.assertEqual(built.count(f'"{action}"'), 1)
            self.assertIn(f'{{"fortifications" "{action}"}}', preset[1])

    def test_marker_entities(self):
        folder = self.res / "entity/service/pointer"
        for entity, _ in BUTTONS.values():
            text = strip_comments(self.read(f"entity/service/pointer/{entity}.def"))
            self.assertIn(f'{{Extension "{entity}.mdl"}}', text)
            self.assertEqual(text.count("{"), text.count("}"))
            # The vanilla medic zone's props and extender are hardcoded healing: a marker must not inherit them.
            self.assertNotIn("medic_tent", text)
            self.assertIn(f'{{props "{entity}"}}', text)
            # The DLL measures the drag from this volume and must agree on its size.
            side = re.search(r"box_side = (\d+)\.f;", (REPO / "mods/defend_position_module.hpp").read_text("utf-8"))[1]
            self.assertIn(f"{{Box 4 {side} {side}}}", text)
            self.assertTrue((folder / f"{entity}.mdl").is_file(), entity)
        self.assertIn('{Sprite "defend_ring.ebm"', self.read("entity/service/pointer/defend_zone.def"))
        # The line marker: our skeleton, material, and a mesh and texture we generate (nothing from the game).
        line_mdl = strip_comments(self.read("entity/service/pointer/defend_line.mdl"))
        self.assertIn('{VolumeView "defend_line.ply"}', line_mdl)
        self.assertIn('{bone "pointer"', line_mdl)   # the placement volume hangs on it
        self.assertEqual(line_mdl.count("{"), line_mdl.count("}"))
        ply = (folder / "defend_line.ply").read_bytes()
        self.assertTrue(ply.startswith(b"EPLYBNDS"))
        self.assertIn(b"defend_line.mtl", ply)
        self.assertEqual(len(ply), 8 + 24 + 4 + 16 + 16 + 4 + 8 + 4 * 32 + 4 + 4 + 12 * 2)
        self.assertIn('{diffuse "defend_line"}', self.read("entity/service/pointer/defend_line.mtl"))
        dds = (folder / "defend_line.dds").read_bytes()
        self.assertEqual((dds[:4], len(dds)), (b"DDS ", 128 + 512 * 64 * 4))
        for name in ("defend_ring.ebm", "defend_ring.tga"):
            self.assertTrue((folder / name).is_file(), name)
        self.assertIn('{Frame "defend_ring.tga"}', (folder / "defend_ring.ebm").read_text("latin-1"))

    def test_entity_names_do_not_shadow_vanilla(self):
        with zipfile.ZipFile(GAME / "resource" / "entity" / "entity.pak") as z:
            names = {Path(n).stem.lower() for n in z.namelist() if n.lower().endswith(".def")}
        for entity, _ in BUTTONS.values():
            self.assertNotIn(entity, names)

    def test_icons_follow_the_button_name(self):
        icons = sorted(p.name for p in (self.res / "interface/scene/panel_control").glob("*.tga"))
        self.assertEqual(icons, sorted(f"{action}_{n:02d}.tga" for action in BUTTONS for n in range(4)))
        with zipfile.ZipFile(GAME / "resource" / "interface" / "scene.pak") as z:
            vanilla_icons = {Path(n).name for n in z.namelist() if n.startswith("scene/panel_control/")}
        self.assertFalse(vanilla_icons & set(icons), "icon names collide with vanilla icons")

    def test_nothing_else_is_shipped(self):
        shipped = sorted(p.relative_to(self.res).as_posix() for p in self.res.rglob("*") if p.is_file())
        self.assertEqual(len(shipped), 20, shipped)


if __name__ == "__main__":
    unittest.main()
