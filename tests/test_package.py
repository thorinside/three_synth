import json
import os
import sys
import tempfile
import unittest
import zipfile

REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(REPO_ROOT, "scripts"))

import generate_presets as gp
import package_release as pr


class PackageReleaseTest(unittest.TestCase):
    def test_packages_starter_presets_into_sd_card_layout(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            plugin_path = os.path.join(tmpdir, "three_synth.o")
            plugin_bytes = b"\x7fELFmock-disting-nt-plugin-object"
            with open(plugin_path, "wb") as f:
                f.write(plugin_bytes)

            zip_path = os.path.join(tmpdir, "out", "three_synth.zip")
            presets_dir = os.path.join(REPO_ROOT, "presets")

            entries = pr.build_package(plugin_path, presets_dir, zip_path)
            self.assertTrue(os.path.isfile(zip_path))

            expected_preset_names = sorted(
                f"presets/Three/{fname}"
                for eng, name, fname, _ in gp.catalog()
                if (eng, name) in gp.STARTER_PRESETS
            )
            expected_entries = ["programs/plug-ins/three_synth.o"] + expected_preset_names
            self.assertEqual(entries, expected_entries)

            # Extract onto a simulated SD card root and verify layout and contents.
            sd_root = os.path.join(tmpdir, "sdcard")
            with zipfile.ZipFile(zip_path, "r") as zf:
                self.assertIsNone(zf.testzip())
                self.assertEqual(zf.namelist(), expected_entries)
                zf.extractall(sd_root)

            extracted_plugin = os.path.join(sd_root, "programs", "plug-ins", "three_synth.o")
            self.assertTrue(os.path.isfile(extracted_plugin))
            with open(extracted_plugin, "rb") as f:
                self.assertEqual(f.read(), plugin_bytes)

            extracted_presets_dir = os.path.join(sd_root, "presets", "Three")
            self.assertTrue(os.path.isdir(extracted_presets_dir))
            extracted_items = sorted(os.listdir(extracted_presets_dir))
            self.assertEqual(
                extracted_items,
                sorted(os.path.basename(p) for p in expected_preset_names),
            )
            for item in extracted_items:
                extracted_path = os.path.join(extracted_presets_dir, item)
                self.assertTrue(os.path.isfile(extracted_path))
                with open(extracted_path, "r", encoding="utf-8") as ef, \
                        open(os.path.join(presets_dir, item), "r", encoding="utf-8") as sf:
                    self.assertEqual(json.load(ef), json.load(sf))

    def test_flattens_nested_engine_subfolders(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            plugin_path = os.path.join(tmpdir, "three_synth.o")
            with open(plugin_path, "wb") as f:
                f.write(b"\x7fELFdata")

            presets_dir = os.path.join(tmpdir, "presets")
            os.makedirs(os.path.join(presets_dir, "vector"))
            os.makedirs(os.path.join(presets_dir, "halyard"))
            with open(os.path.join(presets_dir, "vector", "a.json"), "w", encoding="utf-8") as f:
                json.dump({"kind": "disting NT preset", "name": "A"}, f)
            with open(os.path.join(presets_dir, "halyard", "b.json"), "w", encoding="utf-8") as f:
                json.dump({"kind": "disting NT preset", "name": "B"}, f)

            zip_path = os.path.join(tmpdir, "three_synth.zip")
            entries = pr.build_package(plugin_path, presets_dir, zip_path)
            self.assertEqual(
                entries,
                [
                    "programs/plug-ins/three_synth.o",
                    "presets/Three/a.json",
                    "presets/Three/b.json",
                ],
            )

    def test_rejects_filename_collisions_including_case_insensitive(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            plugin_path = os.path.join(tmpdir, "three_synth.o")
            with open(plugin_path, "wb") as f:
                f.write(b"\x7fELFdata")

            presets_dir = os.path.join(tmpdir, "presets")
            os.makedirs(os.path.join(presets_dir, "vector"))
            os.makedirs(os.path.join(presets_dir, "strata"))
            with open(os.path.join(presets_dir, "vector", "Copper.json"), "w", encoding="utf-8") as f:
                json.dump({"name": "V"}, f)
            with open(os.path.join(presets_dir, "strata", "copper.json"), "w", encoding="utf-8") as f:
                json.dump({"name": "S"}, f)

            zip_path = os.path.join(tmpdir, "three_synth.zip")
            with self.assertRaises(ValueError) as ctx:
                pr.build_package(plugin_path, presets_dir, zip_path)
            self.assertIn("collision", str(ctx.exception).lower())
            self.assertFalse(os.path.exists(zip_path))

    def test_rejects_missing_plugin_empty_presets_and_bad_archive(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            empty_presets = os.path.join(tmpdir, "empty_presets")
            os.makedirs(empty_presets)
            plugin_path = os.path.join(tmpdir, "three_synth.o")
            zip_path = os.path.join(tmpdir, "three_synth.zip")

            with self.assertRaises(ValueError):
                pr.build_package(plugin_path, os.path.join(REPO_ROOT, "presets"), zip_path)

            with open(plugin_path, "wb") as f:
                f.write(b"\x7fELFdata")

            with self.assertRaises(ValueError):
                pr.build_package(plugin_path, empty_presets, zip_path)

            # Reject nested preset paths during verify_archive
            bad_zip = os.path.join(tmpdir, "bad.zip")
            with zipfile.ZipFile(bad_zip, "w") as zf:
                zf.writestr("programs/plug-ins/three_synth.o", b"\x7fELFdata")
                zf.writestr("presets/Three/vector/nested.json", "{}")
            with self.assertRaises(ValueError):
                pr.verify_archive(bad_zip)


if __name__ == "__main__":
    unittest.main()
