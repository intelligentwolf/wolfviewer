#!/usr/bin/env python3
"""Unit tests for scripts/spv_store_check.py."""
import json
import os
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import spv_store_check  # noqa: E402

TRANSFORM_A = "d689cc0bd2a71a41f7cffef468f97651"
TRANSFORM_B = "9d209920e9359cc478e64feb5c568951"
SHADERS_A = "877c56aa3674441303ad461f1e93e37f"
SHADERS_B = "11111111111111111111111111111111"
KEY_CANON = "000212520d8a05a5c8b35e9cf821e77c"
KEY_ALIAS = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
KEY_ORPHAN = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"


def _write_json(path, data):
    with open(path, "w", encoding="utf-8") as fh:
        json.dump(data, fh, indent=1, sort_keys=True)


def _write_bytes(path, data):
    with open(path, "wb") as fh:
        fh.write(data)


def _make_valid_store(root, transform=TRANSFORM_A, shaders=SHADERS_A, complete=True, quick=False, with_alias=True):
    spv_dir = os.path.join(root, "app_settings", "shaders", "spv")
    os.makedirs(spv_dir, exist_ok=True)
    _write_bytes(os.path.join(spv_dir, "wolfvk_composite.vert.spv"), b"\x03\x02\x23\x07")
    _write_bytes(os.path.join(spv_dir, "wolfvk_composite.frag.spv"), b"\x03\x02\x23\x07")
    _write_bytes(os.path.join(spv_dir, f"{KEY_CANON}.vert.spv"), b"\x03\x02\x23\x07")
    _write_bytes(os.path.join(spv_dir, f"{KEY_CANON}.frag.spv"), b"\x03\x02\x23\x07")
    manifest = {
        KEY_CANON: {"spv": KEY_CANON, "names": ["test"]},
    }
    if with_alias:
        manifest[KEY_ALIAS] = {"spv": KEY_CANON, "names": ["test_alias"]}
        with open(os.path.join(spv_dir, "aliases.txt"), "w", encoding="utf-8") as fh:
            fh.write(f"{KEY_ALIAS} {KEY_CANON}\n")
    _write_json(os.path.join(spv_dir, "manifest.json"), manifest)
    _write_json(os.path.join(spv_dir, "summary.json"), {
        "programs": 10,
        "compiled": 10,
        "spv_programs": 1,
        "recipes": len(manifest),
        "min_ratio": 0.6,
        "quick": quick,
    })
    _write_json(os.path.join(spv_dir, "stamp.json"), {
        "complete": complete,
        "programs": 10,
        "compiled": 10,
        "recipes": len(manifest),
        "transform": transform,
        "shaders": shaders,
        "options": {"filter": "", "profiles": [], "quick": quick, "scenarios": [], "strip_unused": False},
    })
    return spv_dir


def _make_binary(root, name, tag_value):
    path = os.path.join(root, name)
    _write_bytes(path, b"ELF\x00padding" + b"WOLFVK_EXPECTED_TRANSFORM_MD5=" + tag_value.encode("ascii") + b"\x00tail")
    return path


class TestSpvStoreCheck(unittest.TestCase):
    def test_valid_store_and_matching_binary_pass(self):
        with tempfile.TemporaryDirectory() as tmp:
            spv = _make_valid_store(tmp)
            exe = _make_binary(tmp, "wolfviewer", TRANSFORM_A)
            errs, line = spv_store_check.check(
                spv,
                expected_transform=TRANSFORM_A,
                expected_shaders=SHADERS_A,
                binaries=[exe],
                require_release=True,
            )
            self.assertEqual(errs, [])
            self.assertIn(TRANSFORM_A[:12], line)
            self.assertIn(SHADERS_A[:12], line)

    def test_missing_stamp_fails(self):
        with tempfile.TemporaryDirectory() as tmp:
            spv = _make_valid_store(tmp)
            os.remove(os.path.join(spv, "stamp.json"))
            errs, _ = spv_store_check.check(spv, require_release=True)
            self.assertTrue(any("stamp.json" in e for e in errs), errs)

    def test_incomplete_stamp_fails(self):
        with tempfile.TemporaryDirectory() as tmp:
            spv = _make_valid_store(tmp, complete=False)
            errs, _ = spv_store_check.check(spv, require_release=True)
            self.assertTrue(any("complete=False" in e for e in errs), errs)

    def test_quick_store_rejected_for_release_allowed_for_dev(self):
        with tempfile.TemporaryDirectory() as tmp:
            spv = _make_valid_store(tmp, quick=True)
            errs_rel, _ = spv_store_check.check(spv, require_release=True)
            self.assertTrue(any("quick=true" in e for e in errs_rel), errs_rel)
            errs_dev, _ = spv_store_check.check(spv, require_release=False)
            self.assertEqual(errs_dev, [])

    def test_stale_transform_fails(self):
        with tempfile.TemporaryDirectory() as tmp:
            spv = _make_valid_store(tmp, transform=TRANSFORM_B)
            errs, _ = spv_store_check.check(spv, expected_transform=TRANSFORM_A, require_release=True)
            self.assertTrue(any("transform" in e and TRANSFORM_B in e for e in errs), errs)

    def test_stale_shaders_fails(self):
        with tempfile.TemporaryDirectory() as tmp:
            spv = _make_valid_store(tmp, shaders=SHADERS_B)
            errs, _ = spv_store_check.check(spv, expected_shaders=SHADERS_A, require_release=True)
            self.assertTrue(any("shaders" in e and SHADERS_B in e for e in errs), errs)

    def test_binary_mismatch_fails(self):
        with tempfile.TemporaryDirectory() as tmp:
            spv = _make_valid_store(tmp, transform=TRANSFORM_B)
            exe = _make_binary(tmp, "wolfviewer", TRANSFORM_A)
            errs, _ = spv_store_check.check(spv, binaries=[exe], require_release=True)
            self.assertTrue(any("expects transform" in e and TRANSFORM_A in e for e in errs), errs)

    def test_empty_binary_tag_fails(self):
        with tempfile.TemporaryDirectory() as tmp:
            spv = _make_valid_store(tmp)
            exe = _make_binary(tmp, "wolfviewer", "")
            errs, _ = spv_store_check.check(spv, binaries=[exe], require_release=True)
            self.assertTrue(any("empty WOLFVK_TRANSFORM_MD5" in e for e in errs), errs)

    def test_orphan_spv_fails(self):
        with tempfile.TemporaryDirectory() as tmp:
            spv = _make_valid_store(tmp)
            _write_bytes(os.path.join(spv, f"{KEY_ORPHAN}.frag.spv"), b"\x03\x02\x23\x07")
            errs, _ = spv_store_check.check(spv, require_release=True)
            self.assertTrue(any("orphan" in e and KEY_ORPHAN in e for e in errs), errs)

    def test_missing_or_mismatched_alias_fails(self):
        with tempfile.TemporaryDirectory() as tmp:
            spv = _make_valid_store(tmp, with_alias=True)
            with open(os.path.join(spv, "aliases.txt"), "w", encoding="utf-8") as fh:
                fh.write(f"{KEY_ALIAS} {KEY_ORPHAN}\n")
            errs, _ = spv_store_check.check(spv, require_release=True)
            self.assertTrue(any("aliases.txt" in e for e in errs), errs)

            os.remove(os.path.join(spv, "aliases.txt"))
            errs2, _ = spv_store_check.check(spv, require_release=True)
            self.assertTrue(any("aliases.txt is missing" in e for e in errs2), errs2)

    def test_chunk_boundary_tag_scan(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "big_bin")
            pad = b"X" * (spv_store_check._CHUNK_SIZE - 10)
            tag = b"WOLFVK_EXPECTED_TRANSFORM_MD5=" + TRANSFORM_A.encode("ascii") + b"\x00"
            _write_bytes(path, pad + tag + b"Y" * 1024)
            got, err = spv_store_check.extract_binary_transform_md5(path)
            self.assertIsNone(err)
            self.assertEqual(got, TRANSFORM_A)


if __name__ == "__main__":
    unittest.main()
