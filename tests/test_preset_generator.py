import json
import os
import subprocess
import sys
import tempfile
import unittest

REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(REPO_ROOT, "scripts"))

import generate_presets as gp


class PresetGeneratorTest(unittest.TestCase):
    def test_catalog_count_and_schema(self):
        entries = gp.catalog()
        self.assertEqual(len(entries), 28)
        engines = [e[0] for e in entries]
        self.assertEqual(engines.count("vector"), 8)
        self.assertEqual(engines.count("halyard"), 12)
        self.assertEqual(engines.count("strata"), 8)

        for eng, name, fname, doc in entries:
            self.assertEqual(doc["kind"], "disting NT preset")
            self.assertEqual(doc["version"], 2)
            self.assertTrue(fname.endswith(".json"))
            self.assertEqual(len(doc["slots"]), 1)
            slot = doc["slots"][0]
            self.assertEqual(slot["guid"], "Thre")
            self.assertEqual(slot["name"], "Three")
            params = slot["parameters"]
            # Bypass (0) + 166 plugin parameters = 167 integers
            self.assertEqual(len(params), 167, f"{eng}/{name} length mismatch")
            self.assertEqual(params[0], 0, "Bypass must default to 0 (Off)")
            self.assertEqual(params[1], gp.ENGINE_NAMES[eng])
            self.assertTrue(all(isinstance(v, int) for v in params))

    def test_tempo_conversions_without_sequencer(self):
        by_key = {(eng, name): doc["slots"][0]["parameters"][1:]
                  for eng, name, _, doc in gp.catalog()}

        # Halyard Night Drive: l1s=1, l1d=1 (4 bars = 16 beats), bpm=106 -> ~0.1104 Hz
        nd = by_key[("halyard", "Night Drive")]
        expected_l1_raw = gp.log_param(106.0 / (60.0 * 16.0), 0.03, 40.0)
        self.assertEqual(nd[86], expected_l1_raw)
        # Delay: dt=3 (0.75 beat) at 106 bpm -> 425 ms
        self.assertEqual(nd[92], round((60.0 / 106.0) * 0.75 * 1000.0))

        # Halyard Weather System: dt=4 (1 beat) at 48 bpm -> 1250 ms
        ws = by_key[("halyard", "Weather System")]
        self.assertEqual(ws[92], 1250)

        # Strata Slow Tides: dotted 8th at 58 bpm -> 45000 / 58 = 776 ms
        st = by_key[("strata", "Slow Tides")]
        self.assertEqual(st[139], 776)

    def test_starter_presets_on_disk_match_generator(self):
        presets_dir = os.path.join(REPO_ROOT, "presets")
        self.assertTrue(os.path.isdir(presets_dir))
        starter_entries = [
            e for e in gp.catalog() if (e[0], e[1]) in gp.STARTER_PRESETS
        ]
        self.assertEqual(len(starter_entries), 6)
        expected_fnames = {fname for _, _, fname, _ in starter_entries}
        disk_fnames = {
            f for f in os.listdir(presets_dir)
            if not f.startswith(".") and f.endswith(".json")
        }
        self.assertEqual(disk_fnames, expected_fnames)
        for _, _, fname, expected_doc in starter_entries:
            path = os.path.join(presets_dir, fname)
            self.assertTrue(os.path.isfile(path), f"Missing starter preset {path}")
            with open(path, "r", encoding="utf-8") as f:
                disk_doc = json.load(f)
            self.assertEqual(disk_doc, expected_doc)

    def test_all_28_presets_load_and_render_in_cpp_plugin(self):
        loader = os.path.join(REPO_ROOT, "build", "unit", "preset_loader_test")
        self.assertTrue(os.path.isfile(loader), f"Expected compiled {loader}")

        with tempfile.TemporaryDirectory() as tmpdir:
            subprocess.check_call([
                sys.executable,
                os.path.join(REPO_ROOT, "scripts", "generate_presets.py"),
                "--all",
                "--out-dir", tmpdir,
            ], stdout=subprocess.DEVNULL)

            lines = []
            for fname in sorted(os.listdir(tmpdir)):
                if not fname.endswith(".json"):
                    continue
                with open(os.path.join(tmpdir, fname), "r", encoding="utf-8") as f:
                    doc = json.load(f)
                params = doc["slots"][0]["parameters"]
                self.assertEqual(params[0], 0)
                plugin_vals = ",".join(str(v) for v in params[1:])
                lines.append(f"{fname}|{plugin_vals}\n")

            self.assertEqual(len(lines), 28)
            env = dict(os.environ)
            env["ASAN_OPTIONS"] = "detect_leaks=0"
            proc = subprocess.run(
                [loader],
                input="".join(lines),
                text=True,
                capture_output=True,
                env=env,
                check=False,
            )
            self.assertEqual(proc.returncode, 0, msg=proc.stdout + proc.stderr)
            self.assertIn("validated 28 presets cleanly", proc.stdout)


if __name__ == "__main__":
    unittest.main()
