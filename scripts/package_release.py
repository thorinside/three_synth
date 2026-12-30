#!/usr/bin/env python3
"""Build and verify the Disting NT SD-card release .zip archive for Three."""

import argparse
import json
import os
import posixpath
import sys
import tempfile
import zipfile

DEFAULT_PLUGIN = "plugins/three_synth.o"
DEFAULT_PRESETS_DIR = "presets"
DEFAULT_OUTPUT = "build/three_synth.zip"
PLUGIN_ARCHIVE_PATH = "programs/plug-ins/three_synth.o"
PRESETS_ARCHIVE_DIR = "presets/Three"


def collect_presets(presets_dir):
    """Collect and flatten all starter preset .json files from presets_dir.

    Returns a sorted list of (archive_path, source_path) tuples. Fails if no
    presets are found, if any preset is invalid JSON, or if flattening causes a
    filename collision (including case-insensitive collisions for FAT32/exFAT SD cards).
    """
    if not os.path.isdir(presets_dir):
        raise ValueError(f"Presets directory not found: {presets_dir}")

    seen_lower = {}
    collected = []

    for root, dirs, files in os.walk(presets_dir):
        dirs.sort()
        for fname in sorted(files):
            if fname.startswith(".") or not fname.endswith(".json"):
                continue
            src_path = os.path.join(root, fname)
            key = fname.lower()
            if key in seen_lower:
                raise ValueError(
                    f"Preset filename collision when flattening into {PRESETS_ARCHIVE_DIR}/: "
                    f"'{seen_lower[key]}' and '{src_path}'"
                )
            seen_lower[key] = src_path

            with open(src_path, "r", encoding="utf-8") as f:
                try:
                    doc = json.load(f)
                except json.JSONDecodeError as exc:
                    raise ValueError(f"Invalid JSON in preset '{src_path}': {exc}") from exc
            if not isinstance(doc, dict):
                raise ValueError(f"Preset JSON root must be an object: '{src_path}'")

            archive_path = posixpath.join(PRESETS_ARCHIVE_DIR, fname)
            collected.append((archive_path, src_path))

    if not collected:
        raise ValueError(f"No starter preset .json files found in '{presets_dir}'")

    collected.sort(key=lambda item: item[0])
    return collected


def verify_archive(zip_path, expected_plugin_path=None, expected_presets=None):
    """Verify archive integrity and exact Disting NT SD-card layout."""
    if not os.path.isfile(zip_path):
        raise ValueError(f"Archive not found: {zip_path}")

    with zipfile.ZipFile(zip_path, "r") as zf:
        bad_member = zf.testzip()
        if bad_member is not None:
            raise ValueError(f"Corrupt archive entry '{bad_member}' in '{zip_path}'")

        names = zf.namelist()
        if len(names) != len(set(names)):
            raise ValueError(f"Duplicate entries detected in '{zip_path}'")

        file_entries = []
        for name in names:
            if name.startswith("/") or ".." in name.split("/"):
                raise ValueError(f"Unsafe archive path '{name}' in '{zip_path}'")
            if name.endswith("/"):
                continue
            file_entries.append(name)

        if PLUGIN_ARCHIVE_PATH not in file_entries:
            raise ValueError(
                f"Archive '{zip_path}' is missing '{PLUGIN_ARCHIVE_PATH}'"
            )

        preset_entries = [n for n in file_entries if n != PLUGIN_ARCHIVE_PATH]
        if not preset_entries:
            raise ValueError(f"Archive '{zip_path}' contains no presets")

        seen_lower = set()
        for entry in preset_entries:
            parent = posixpath.dirname(entry)
            base = posixpath.basename(entry)
            if parent != PRESETS_ARCHIVE_DIR or not base.endswith(".json"):
                raise ValueError(
                    f"Unexpected archive entry '{entry}'; expected only "
                    f"'{PLUGIN_ARCHIVE_PATH}' and '{PRESETS_ARCHIVE_DIR}/*.json'"
                )
            lower_base = base.lower()
            if lower_base in seen_lower:
                raise ValueError(f"Case-insensitive preset collision in archive: '{entry}'")
            seen_lower.add(lower_base)
            try:
                doc = json.loads(zf.read(entry).decode("utf-8"))
            except (UnicodeDecodeError, json.JSONDecodeError) as exc:
                raise ValueError(f"Invalid preset JSON in archive entry '{entry}': {exc}") from exc
            if not isinstance(doc, dict):
                raise ValueError(f"Preset JSON root must be an object in '{entry}'")

        if expected_plugin_path is not None:
            with open(expected_plugin_path, "rb") as f:
                expected_plugin_bytes = f.read()
            actual_plugin_bytes = zf.read(PLUGIN_ARCHIVE_PATH)
            if actual_plugin_bytes != expected_plugin_bytes:
                raise ValueError(
                    f"Archive entry '{PLUGIN_ARCHIVE_PATH}' does not match '{expected_plugin_path}'"
                )

        if expected_presets is not None:
            expected_map = dict(expected_presets)
            if set(preset_entries) != set(expected_map.keys()):
                raise ValueError(
                    f"Archive presets {sorted(preset_entries)} do not match "
                    f"expected {sorted(expected_map.keys())}"
                )
            for arc_path, src_path in expected_presets:
                with open(src_path, "rb") as f:
                    expected_bytes = f.read()
                if zf.read(arc_path) != expected_bytes:
                    raise ValueError(
                        f"Archive entry '{arc_path}' does not match '{src_path}'"
                    )

        return file_entries


def _write_file_entry(zf, src_path, archive_path):
    with open(src_path, "rb") as f:
        data = f.read()
    info = zipfile.ZipInfo.from_file(src_path, arcname=archive_path)
    info.compress_type = zipfile.ZIP_DEFLATED
    info.external_attr = 0o644 << 16
    zf.writestr(info, data, compress_type=zipfile.ZIP_DEFLATED)


def build_package(plugin_path, presets_dir, output_path):
    """Create and verify the SD-card release archive at output_path."""
    if not os.path.isfile(plugin_path):
        raise ValueError(f"Plugin object not found: {plugin_path}")
    if os.path.getsize(plugin_path) == 0:
        raise ValueError(f"Plugin object is empty: {plugin_path}")

    presets = collect_presets(presets_dir)

    out_dir = os.path.dirname(os.path.abspath(output_path))
    os.makedirs(out_dir, exist_ok=True)

    fd, tmp_path = tempfile.mkstemp(prefix=".three_synth_", suffix=".zip", dir=out_dir)
    os.close(fd)
    try:
        with zipfile.ZipFile(tmp_path, "w", compression=zipfile.ZIP_DEFLATED) as zf:
            _write_file_entry(zf, plugin_path, PLUGIN_ARCHIVE_PATH)
            for archive_path, src_path in presets:
                _write_file_entry(zf, src_path, archive_path)
        verify_archive(tmp_path, expected_plugin_path=plugin_path, expected_presets=presets)
        os.replace(tmp_path, output_path)
    except Exception:
        if os.path.exists(tmp_path):
            os.unlink(tmp_path)
        raise

    return [PLUGIN_ARCHIVE_PATH] + [arc for arc, _ in presets]


def main(argv=None):
    parser = argparse.ArgumentParser(
        description="Build and verify the Disting NT SD-card release zip archive."
    )
    parser.add_argument("--plugin", default=DEFAULT_PLUGIN,
                        help="Path to compiled ARM plugin .o (default: plugins/three_synth.o)")
    parser.add_argument("--presets-dir", default=DEFAULT_PRESETS_DIR,
                        help="Directory containing starter preset .json files (default: presets)")
    parser.add_argument("--output", default=DEFAULT_OUTPUT,
                        help="Output zip path (default: build/three_synth.zip)")
    parser.add_argument("--verify-only", action="store_true",
                        help="Only verify an existing archive at --output")
    args = parser.parse_args(argv)

    try:
        if args.verify_only:
            entries = verify_archive(args.output)
            print(f"OK: {args.output} verified ({len(entries)} entries)")
            for entry in entries:
                print(f"  - {entry}")
            return 0

        entries = build_package(args.plugin, args.presets_dir, args.output)
        size = os.path.getsize(args.output)
        print(f"Packaged: {args.output} ({size} bytes, {len(entries)} entries)")
        for entry in entries:
            print(f"  - {entry}")
        return 0
    except ValueError as exc:
        print(f"FAIL: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
