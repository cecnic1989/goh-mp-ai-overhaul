"""The hand-driven sandbox mission: two player squads, no cutscene, no script that takes control away."""

import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "scripts"))
import live_mission as m  # noqa: E402


class SandboxTests(unittest.TestCase):
    def setUp(self):
        self.text = m.generate("sandbox")
        self.objects = m.validate(self.text)

    def test_two_full_player_squads(self):
        mine = [o for o in self.objects if o[0] == "Human" and ["Player", "0"] in o]
        # 16 squad members plus the hidden completion witness.
        self.assertEqual(len(mine), 2 * len(m.SANDBOX_SQUAD) + 1)
        for breed in set(m.SANDBOX_SQUAD):
            self.assertEqual(sum(o[1] == m.GER + breed for o in mine) - (breed == m.RIFLE),
                             2 * m.SANDBOX_SQUAD.count(breed))
        self.assertEqual(self.text.count('"squad_create"'), 2)

    def test_player_keeps_camera_and_hud(self):
        self.assertNotIn('{"scenario"', self.text)
        self.assertIn("{control user}", self.text)

    def test_enemy_present_but_passive(self):
        enemy = [o for o in self.objects if o[0] == "Human" and ["Player", "2"] in o]
        self.assertEqual(len(enemy), 3)
        self.assertEqual(self.text.count("{control AI}{move_mode hold}{fire_mode hold}"), 3)

        self.assertEqual(sum(["Impregnability", "full"] in o for o in enemy), 3)

    def test_squads_are_never_deleted(self):
        self.assertNotIn('{"delete"', self.text)

    def test_other_suites_still_cut_and_clear(self):
        scripted = m.generate("infantry")
        self.assertIn('{"scenario"', scripted)
        self.assertIn('{"delete"', scripted)

    def test_cannot_be_run_or_graded(self):
        import contextlib
        import io
        import live_harness
        for cmd in ("run", "grade"):
            with self.assertRaises(SystemExit), contextlib.redirect_stderr(io.StringIO()):
                live_harness.main([cmd, "--suite", "sandbox"])


if __name__ == "__main__":
    unittest.main()
