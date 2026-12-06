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
ACTION = "defend_position"
ENTITY = "defend_zone"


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
        steamapps = GAME.parents[1]
        done = subprocess.run(
            ["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", str(SCRIPT),
             "-Out", str(cls.out), "-SteamApps", str(steamapps)],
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
        self.assertRegex(tail, rf'\("defend_marker"\s+name\({ACTION}\)\s+entity\({ENTITY}\)')
        self.assertIn('{Entity "%entity"}', tail)   # the marker is its own cursor preview
        self.assertIn('{Key "actions/%name"}', tail)
        self.assertIn("{AbleRotate}", tail)
        self.assertNotIn("ScaleFromSize", tail, "with it the drag sets a size and no facing")
        self.assertNotIn("HideLdragArrow", tail, "the drag arrow is how the player sets a facing")
        for a, b in ("{}", "()"):
            self.assertEqual(tail.count(a), tail.count(b), f"unbalanced {a}{b} in the appended action")

    def test_action_name_is_new(self):
        base = strip_comments(vanilla("interface/interface.pak", "action/fortify.set"))
        self.assertNotIn(f"name({ACTION})", base)
        self.assertNotIn('"defend_marker"', base)

    def test_panel_button_uses_a_free_slot(self):
        base = vanilla("gamelogic.pak", "set/panel_control/right_special.set")
        built = self.read("set/panel_control/right_special.set")
        self.assert_only_adds(base, built, expected_added=4)
        self.assertNotRegex(strip_comments(base), r"\{position 2 2\}", "slot (2,2) is no longer free in vanilla")
        block = re.search(rf"\{{{ACTION}\b(.*?)\n\t\}}", strip_comments(built), re.S)
        self.assertIsNotNone(block, "button block missing")
        self.assertIn("{position 2 2}", block[1])
        self.assertIn('{condition "human disabled"}', block[1])
        clean = strip_comments(built)
        self.assertEqual(clean.count("{"), clean.count("}"))

    def test_ability_added_once_to_basic_preset(self):
        base = vanilla("gamelogic.pak", "set/breed/presets/perks/skills.inc")
        built = self.read("set/breed/presets/perks/skills.inc")
        self.assert_only_adds(base, built, expected_added=1)
        self.assertEqual(built.count(f'"{ACTION}"'), 1)
        preset = re.search(r'\(define "fortification"(.*?)\n\)', built, re.S)
        self.assertIsNotNone(preset)
        self.assertIn(f'{{"fortifications" "{ACTION}"}}', preset[1])

    def test_marker_entities(self):
        zone = strip_comments(self.read(f"entity/service/pointer/{ENTITY}.def"))
        self.assertIn(f'{{Extension "{ENTITY}.mdl"}}', zone)
        self.assertEqual(zone.count("{"), zone.count("}"))
        # The vanilla medic zone's props and extender are hardcoded healing: the marker must not inherit them.
        self.assertNotIn("medic_tent", zone)
        self.assertIn(f'{{props "{ENTITY}"}}', zone)
        self.assertIn('{Sprite "defend_ring.ebm"', zone)
        folder = self.res / "entity/service/pointer"
        for name in (f"{ENTITY}.mdl", "defend_ring.ebm", "defend_ring.tga"):
            self.assertTrue((folder / name).is_file(), name)
        self.assertIn('{Frame "defend_ring.tga"}', (folder / "defend_ring.ebm").read_text("latin-1"))

    def test_entity_names_do_not_shadow_vanilla(self):
        with zipfile.ZipFile(GAME / "resource" / "entity" / "entity.pak") as z:
            names = {Path(n).stem.lower() for n in z.namelist() if n.lower().endswith(".def")}
        self.assertNotIn(ENTITY, names)

    def test_icons_follow_the_button_name(self):
        icons = sorted(p.name for p in (self.res / "interface/scene/panel_control").glob("*.tga"))
        self.assertEqual(icons, [f"{ACTION}_{n:02d}.tga" for n in range(4)])
        with zipfile.ZipFile(GAME / "resource" / "interface" / "scene.pak") as z:
            vanilla_icons = {Path(n).name for n in z.namelist() if n.startswith("scene/panel_control/")}
        self.assertFalse(vanilla_icons & set(icons), "icon names collide with vanilla icons")

    def test_nothing_else_is_shipped(self):
        shipped = sorted(p.relative_to(self.res).as_posix() for p in self.res.rglob("*") if p.is_file())
        self.assertEqual(len(shipped), 11, shipped)


if __name__ == "__main__":
    unittest.main()
