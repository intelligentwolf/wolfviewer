#!/usr/bin/env python3
"""[G7 2026-11-11] Is a packaged Vulkan SPIR-V store (app_settings/shaders/spv) complete enough to ship?

W101 shipped with no SPIR-V at all, and the old gates only asked for the composite pair, manifest.json and ONE program
file, so a store that was mostly missing (a stale or cut-short scripts/shader_check.py --vulkan-out run, a partial copy)
still went out: every program without its SPIR-V is drawn by OpenGL only, and a Vulkan session then does almost nothing.

Later, a local install could pair a new viewer binary (new WOLFVK_TRANSFORM_MD5) with an older spv/stamp.json, or retain
orphan .spv files from previous incremental builds. This module is the single source of truth used by
indra/newview/viewer_manifest.py, scripts/sync_local_install.sh, and the CLI:
  - the composite pair (wolfvk_composite.vert/.frag.spv: WolfVkScene::init cannot start without it),
    manifest.json, summary.json, and stamp.json;
  - stamp.json complete=true, valid 32-char lowercase hex transform & shaders MD5s, and (when require_release=True)
    neither quick nor filtered/scenario-restricted;
  - summary.json with compiled / programs at least MIN_RATIO (and at least the ratio the build itself required);
  - every program named in manifest.json present as both .vert.spv and .frag.spv, and as many as summary.json says;
  - zero orphan *.spv files in the directory outside wolfvk_composite.{vert,frag}.spv and manifest canonical keys;
  - aliases.txt present and matching every aliased recipe in manifest.json;
  - optional live WolfCore check verifying stamp["transform"] and stamp["shaders"] match the source scripts & shader tree;
  - optional binary check verifying every viewer executable embeds WOLFVK_EXPECTED_TRANSFORM_MD5=<stamp["transform"]>.

Usage:
    python3 scripts/spv_store_check.py <spv dir> [--binary <exe>]... [--wolfcore-dir <dir>]
        [--shader-check <path>] [--shaders-dir <dir>] [--expect-transform <md5>]
        [--expect-shaders <md5>] [--allow-quick]
"""
import argparse
import importlib.util
import json
import os
import re
import sys

# The lowest share of linked programs that must have SPIR-V. 2026-11-11 measurements of the transform (shader_check.py
# --vulkan-out, glslang 16.6.0, this tree's shaders): 924 of 1314 (70%) with --quick; 5207 of 7254 (72%, 18766 recipe
# keys, the size of the W103 release store) with the full CI set. Below 60% the store is "mostly missing", not "the
# known transform gaps".
MIN_RATIO = 0.6

TAG_PREFIX = b"WOLFVK_EXPECTED_TRANSFORM_MD5="
_HEX32_RE = re.compile(r"^[0-9a-f]{32}$")
_HEX_BYTES = frozenset(b"0123456789abcdefABCDEF")
_SPV_NAME_RE = re.compile(r"^([0-9a-f]{32})\.(vert|frag|geom)\.spv$")
_CHUNK_SIZE = 4 * 1024 * 1024


def extract_binary_transform_md5(binary_path):
    """Stream-scan a viewer binary for WOLFVK_EXPECTED_TRANSFORM_MD5=<value>.

    Returns (md5_str, None) where md5_str is "" (open-source build without WolfCore) or a 32-char lowercase hex MD5,
    or (None, error_message) if missing, unreadable, malformed, or conflicting.
    """
    if not os.path.isfile(binary_path):
        return None, "binary not found: %s" % binary_path
    overlap = len(TAG_PREFIX) + 64
    found = set()
    tail = b""
    try:
        with open(binary_path, "rb") as fh:
            while True:
                chunk = fh.read(_CHUNK_SIZE)
                if not chunk:
                    break
                buf = tail + chunk
                start = 0
                while True:
                    idx = buf.find(TAG_PREFIX, start)
                    if idx < 0:
                        break
                    val_start = idx + len(TAG_PREFIX)
                    if len(buf) - val_start < 33 and len(chunk) == _CHUNK_SIZE:
                        # Might be split across chunk boundary; next iteration's tail will include idx.
                        break
                    end = val_start
                    while end < len(buf) and buf[end] in _HEX_BYTES:
                        end += 1
                    val = buf[val_start:end].decode("ascii")
                    if val == "":
                        if end < len(buf) and buf[end] == 0:
                            found.add("")
                        else:
                            return None, "malformed empty %s tag in %s" % (TAG_PREFIX.decode("ascii"), binary_path)
                    elif _HEX32_RE.match(val):
                        found.add(val)
                    else:
                        return None, "malformed %s tag value %r in %s" % (TAG_PREFIX.decode("ascii"), val, binary_path)
                    start = end + 1
                tail = buf[-overlap:] if len(buf) > overlap else buf
    except OSError as e:
        return None, "could not read binary %s: %s" % (binary_path, e)
    if not found:
        return None, "binary %s lacks %s tag" % (binary_path, TAG_PREFIX.decode("ascii"))
    if len(found) > 1:
        return None, "binary %s contains conflicting %s tags: %s" % (
            binary_path, TAG_PREFIX.decode("ascii"), ", ".join(sorted(found)))
    return next(iter(found)), None


def _load_module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    if spec is None or spec.loader is None:
        raise ImportError("cannot load module %s from %s" % (name, path))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def _compute_wolfcore_expectations(spv_dir, wolfcore_dir, shader_check_path, shaders_dir):
    tools_dir = os.path.join(wolfcore_dir, "tools")
    sv_path = os.path.join(tools_dir, "shader_vulkan.py")
    if not os.path.isfile(sv_path):
        return None, None, ["WolfCore dir %s lacks tools/shader_vulkan.py" % wolfcore_dir]
    sc_path = shader_check_path or os.path.join(os.path.dirname(os.path.abspath(__file__)), "shader_check.py")
    if not os.path.isfile(sc_path):
        return None, None, ["shader_check.py not found at %s" % sc_path]
    errors = []
    sys.path.insert(0, tools_dir)
    try:
        try:
            shader_vulkan = _load_module("_spv_check_shader_vulkan", sv_path)
            want_transform = shader_vulkan.transform_md5(sc_path)
        except Exception as e:
            return None, None, ["failed to compute WolfCore transform_md5 from %s: %s" % (sv_path, e)]
        want_shaders = None
        sh_dir = shaders_dir or os.path.dirname(os.path.abspath(spv_dir))
        if os.path.isdir(os.path.join(sh_dir, "class1")):
            try:
                shader_check = _load_module("_spv_check_shader_check", sc_path)
                vault = shader_check.WolfCoreVault(wolfcore_dir)
                want_shaders = shader_vulkan.tree_md5(sh_dir, vault=vault)
            except Exception as e:
                errors.append("failed to compute WolfCore shader tree_md5 for %s: %s" % (sh_dir, e))
        return want_transform, want_shaders, errors
    finally:
        if sys.path and sys.path[0] == tools_dir:
            sys.path.pop(0)


def check(spv_dir, *, expected_transform=None, expected_shaders=None, shaders_dir=None,
          wolfcore_dir=None, shader_check_path=None, binaries=(), require_release=False):
    """A list of reasons the store must not ship (empty: it may), and one line describing it."""
    errors = []
    if not os.path.isdir(spv_dir):
        return ["no SPIR-V directory %s" % spv_dir], ""
    for name in ("wolfvk_composite.vert.spv", "wolfvk_composite.frag.spv", "manifest.json", "summary.json", "stamp.json"):
        p = os.path.join(spv_dir, name)
        if not os.path.isfile(p) or os.path.getsize(p) == 0:
            errors.append("no %s (the Vulkan renderer's SPIR-V step did not run or was cut short: indra/cmake/VulkanShaders.cmake)" % name)
    if errors:
        return errors, ""
    try:
        with open(os.path.join(spv_dir, "manifest.json"), encoding="utf-8") as fh:
            manifest = json.load(fh)
        with open(os.path.join(spv_dir, "summary.json"), encoding="utf-8") as fh:
            summary = json.load(fh)
        with open(os.path.join(spv_dir, "stamp.json"), encoding="utf-8") as fh:
            stamp = json.load(fh)
        programs = int(summary["programs"])
        compiled = int(summary["compiled"])
        spv_programs = int(summary["spv_programs"])
        required = max(MIN_RATIO, float(summary.get("min_ratio", 0.0)))
    except (ValueError, KeyError, TypeError) as e:
        return ["manifest.json, summary.json, or stamp.json unreadable: %s" % e], ""

    if not isinstance(stamp, dict):
        return ["stamp.json is not a JSON object"], ""
    if stamp.get("complete") is not True:
        errors.append("stamp.json says complete=%r (the SPIR-V build did not finish cleanly)" % (stamp.get("complete"),))
    stamp_transform = stamp.get("transform")
    stamp_shaders = stamp.get("shaders")
    if not isinstance(stamp_transform, str) or not _HEX32_RE.match(stamp_transform):
        errors.append("stamp.json transform MD5 is missing or invalid: %r" % (stamp_transform,))
    if not isinstance(stamp_shaders, str) or not _HEX32_RE.match(stamp_shaders):
        errors.append("stamp.json shaders MD5 is missing or invalid: %r" % (stamp_shaders,))

    stamp_opts = stamp.get("options") if isinstance(stamp.get("options"), dict) else {}
    if require_release:
        if summary.get("quick"):
            errors.append("summary.json says quick=true (refusing to ship a --quick SPIR-V store)")
        if stamp_opts.get("quick"):
            errors.append("stamp.json options.quick=true (refusing to ship a --quick SPIR-V store)")
        if stamp_opts.get("filter"):
            errors.append("stamp.json options.filter=%r (refusing to ship a filtered SPIR-V store)" % (stamp_opts.get("filter"),))
        if stamp_opts.get("scenarios"):
            errors.append("stamp.json options.scenarios=%r (refusing to ship a scenario-restricted SPIR-V store)" % (stamp_opts.get("scenarios"),))

    ratio = compiled / programs if programs else 0.0
    if programs <= 0 or ratio < required:
        errors.append("only %d of %d linked programs have SPIR-V (%.0f%%, at least %.0f%% required)" % (compiled, programs, ratio * 100, required * 100))
    keys = {v.get("spv") for v in manifest.values() if isinstance(v, dict) and v.get("spv")}
    missing = ["%s.%s.spv" % (k, st) for k in sorted(keys) for st in ("vert", "frag")
               if not os.path.isfile(os.path.join(spv_dir, "%s.%s.spv" % (k, st))) or os.path.getsize(os.path.join(spv_dir, "%s.%s.spv" % (k, st))) == 0]
    if missing:
        errors.append("%d program file(s) named in manifest.json are missing or empty (first: %s)" % (len(missing), missing[0]))
    if len(keys) != spv_programs:
        errors.append("manifest.json names %d programs, the SPIR-V step wrote %d (summary.json): the store is not one run's output" % (len(keys), spv_programs))

    # Reject orphan .spv files left behind by older runs / incremental copy steps.
    orphans = []
    for entry in sorted(os.listdir(spv_dir)):
        if not entry.endswith(".spv"):
            continue
        if entry in ("wolfvk_composite.vert.spv", "wolfvk_composite.frag.spv"):
            continue
        m = _SPV_NAME_RE.match(entry)
        if not m or m.group(1) not in keys:
            orphans.append(entry)
    if orphans:
        errors.append("%d orphan .spv file(s) not referenced by manifest.json (first: %s)" % (len(orphans), orphans[0]))

    aliased = {k: v["spv"] for k, v in manifest.items() if isinstance(v, dict) and v.get("spv") and v.get("spv") != k}
    if aliased:
        alias_path = os.path.join(spv_dir, "aliases.txt")
        if not os.path.isfile(alias_path) or os.path.getsize(alias_path) == 0:
            errors.append("manifest.json aliases %d recipe(s) to canonical .spv files but aliases.txt is missing or empty" % len(aliased))
        else:
            alias_map = {}
            with open(alias_path, encoding="utf-8") as fh:
                for line in fh:
                    parts = line.split()
                    if len(parts) == 2:
                        alias_map[parts[0]] = parts[1]
            bad_aliases = [k for k, spv in aliased.items() if alias_map.get(k) != spv]
            if bad_aliases:
                errors.append("%d aliased recipe(s) missing or mismatched in aliases.txt (first: %s)" % (len(bad_aliases), bad_aliases[0]))

    if wolfcore_dir:
        wc_transform, wc_shaders, wc_errors = _compute_wolfcore_expectations(
            spv_dir, wolfcore_dir, shader_check_path, shaders_dir)
        errors.extend(wc_errors)
        if wc_transform:
            if expected_transform and expected_transform != wc_transform:
                errors.append("expected transform %s conflicts with WolfCore transform_md5 %s" % (expected_transform, wc_transform))
            elif not expected_transform:
                expected_transform = wc_transform
        if wc_shaders:
            if expected_shaders and expected_shaders != wc_shaders:
                errors.append("expected shaders %s conflicts with WolfCore tree_md5 %s" % (expected_shaders, wc_shaders))
            elif not expected_shaders:
                expected_shaders = wc_shaders

    if expected_transform and isinstance(stamp_transform, str) and stamp_transform != expected_transform:
        errors.append("stamp.json transform %s does not match expected %s (stale SPIR-V store)" % (stamp_transform, expected_transform))
    if expected_shaders and isinstance(stamp_shaders, str) and stamp_shaders != expected_shaders:
        errors.append("stamp.json shaders %s does not match expected %s (stale SPIR-V store)" % (stamp_shaders, expected_shaders))

    for bin_path in binaries:
        bin_md5, bin_err = extract_binary_transform_md5(bin_path)
        if bin_err:
            errors.append(bin_err)
        elif bin_md5 == "":
            errors.append("binary %s was built with empty WOLFVK_TRANSFORM_MD5 (not a Vulkan SPIR-V build)" % bin_path)
        elif isinstance(stamp_transform, str) and bin_md5 != stamp_transform:
            errors.append("binary %s expects transform %s but %s/stamp.json has %s" % (
                bin_path, bin_md5, spv_dir, stamp_transform))

    t_short = stamp_transform[:12] if isinstance(stamp_transform, str) else "invalid"
    s_short = stamp_shaders[:12] if isinstance(stamp_shaders, str) else "invalid"
    line = ("%d of %d linked programs with SPIR-V (%.0f%%), %d program files, %d recipe keys, "
            "transform=%s shaders=%s") % (compiled, programs, ratio * 100, len(keys), len(manifest), t_short, s_short)
    return errors, line


def main(argv):
    ap = argparse.ArgumentParser(description="Verify a WolfViewer Vulkan SPIR-V store (app_settings/shaders/spv).")
    ap.add_argument("spv_dir", help="Path to app_settings/shaders/spv")
    ap.add_argument("--binary", action="append", default=[], help="Viewer binary whose WOLFVK_EXPECTED_TRANSFORM_MD5 tag must match stamp.json")
    ap.add_argument("--wolfcore-dir", help="Path to WolfCore dir containing tools/shader_vulkan.py")
    ap.add_argument("--shader-check", help="Path to scripts/shader_check.py")
    ap.add_argument("--shaders-dir", help="Path to app_settings/shaders (default: parent of spv_dir)")
    ap.add_argument("--expect-transform", help="Expected 32-char lowercase hex transform MD5")
    ap.add_argument("--expect-shaders", help="Expected 32-char lowercase hex shader-tree MD5")
    ap.add_argument("--allow-quick", action="store_true", help="Allow --quick / filtered dev stores")
    args = ap.parse_args(argv[1:])

    errors, line = check(
        args.spv_dir,
        expected_transform=args.expect_transform,
        expected_shaders=args.expect_shaders,
        shaders_dir=args.shaders_dir,
        wolfcore_dir=args.wolfcore_dir,
        shader_check_path=args.shader_check,
        binaries=args.binary,
        require_release=not args.allow_quick,
    )
    if line:
        print("SPIR-V store: " + line)
    for e in errors:
        print("SPIR-V store NOT shippable: " + e, file=sys.stderr)
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
