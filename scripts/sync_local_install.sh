#!/usr/bin/env bash
# Sync a local WolfViewer Linux build (packaged tree + stripped binary + WolfCore + SPIR-V store)
# into a local install folder (default: /home/paulc/firestorm), then verify with spv_store_check.py
# so the installed binary, libwolfcore.so, and app_settings/shaders/spv can never drift apart.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
PACKAGED_DIR="${PACKAGED_DIR:-$REPO_ROOT/build-linux-x86_64/newview/packaged}"
TARGET_DIR="${1:-/home/paulc/firestorm}"

if [ -n "${WOLF_WOLFCORE_DIR:-}" ]; then
    WOLFCORE_DIR="$WOLF_WOLFCORE_DIR"
elif [ -f "$REPO_ROOT/../wolfcore/dist/tools/shader_vulkan.py" ]; then
    WOLFCORE_DIR="$(cd "$REPO_ROOT/../wolfcore/dist" && pwd)"
else
    echo "ERROR: could not find WolfCore dist directory (set WOLF_WOLFCORE_DIR)." >&2
    exit 1
fi

SRC_BIN="$PACKAGED_DIR/bin/do-not-directly-run-wolfviewer-bin"
SRC_AVX2_BIN="$PACKAGED_DIR/bin/do-not-directly-run-wolfviewer-bin-avx2"
SRC_LIB="$WOLFCORE_DIR/libwolfcore.so"

test -x "$SRC_BIN" || { echo "ERROR: missing viewer binary at $SRC_BIN" >&2; exit 1; }
test -f "$SRC_LIB" || { echo "ERROR: missing libwolfcore.so at $SRC_LIB" >&2; exit 1; }
test -d "$PACKAGED_DIR/app_settings/shaders/spv" || { echo "ERROR: missing SPIR-V store in $PACKAGED_DIR" >&2; exit 1; }
test -d "$TARGET_DIR/bin" || { echo "ERROR: target install directory missing $TARGET_DIR/bin" >&2; exit 1; }

# Refuse to overwrite binaries while a viewer from TARGET_DIR is running.
TARGET_REAL="$(readlink -f "$TARGET_DIR")"
for pid_dir in /proc/[0-9]*; do
    exe="$(readlink "$pid_dir/exe" 2>/dev/null || true)"
    case "$exe" in
        "$TARGET_REAL"/*)
            echo "ERROR: WolfViewer is still running from $TARGET_DIR (pid ${pid_dir#/proc/}: $exe). Close it first." >&2
            exit 1
            ;;
    esac
done

echo "Syncing $PACKAGED_DIR -> $TARGET_DIR (WolfCore: $WOLFCORE_DIR)"

# 1. Sync app_settings (with --delete on spv/ so old transform .spv files are purged cleanly).
mkdir -p "$TARGET_DIR/app_settings/shaders/spv"
rsync -a --exclude="shaders/spv/" "$PACKAGED_DIR/app_settings/" "$TARGET_DIR/app_settings/"
rsync -a --delete "$PACKAGED_DIR/app_settings/shaders/spv/" "$TARGET_DIR/app_settings/shaders/spv/"

# 2. Sync skins, build_data.json, and top-level featuretable_linux.txt.
if [ -d "$PACKAGED_DIR/skins" ]; then
    rsync -a "$PACKAGED_DIR/skins/" "$TARGET_DIR/skins/"
fi
cp -a "$PACKAGED_DIR/build_data.json" "$TARGET_DIR/build_data.json"
if [ -f "$PACKAGED_DIR/bin/build_data.json" ]; then
    cp -a "$PACKAGED_DIR/bin/build_data.json" "$TARGET_DIR/bin/build_data.json"
fi
if [ -f "$PACKAGED_DIR/featuretable_linux.txt" ]; then
    cp -a "$PACKAGED_DIR/featuretable_linux.txt" "$TARGET_DIR/featuretable_linux.txt"
fi

# 3. Install libwolfcore.so atomically.
mkdir -p "$TARGET_DIR/lib"
cp -a "$SRC_LIB" "$TARGET_DIR/lib/libwolfcore.so.new"
mv -f "$TARGET_DIR/lib/libwolfcore.so.new" "$TARGET_DIR/lib/libwolfcore.so"

# 4. Stage & strip viewer binary (keeping symbol table off for fast local launch, matching existing install).
STAGED_BIN="$TARGET_DIR/bin/do-not-directly-run-wolfviewer-bin.new"
STAGED_AVX2="$TARGET_DIR/bin/do-not-directly-run-wolfviewer-bin-avx2.new"
trap 'rm -f "$STAGED_BIN" "$STAGED_AVX2"' EXIT

cp -a "$SRC_BIN" "$STAGED_BIN"
strip "$STAGED_BIN"
chmod 755 "$STAGED_BIN"
if [ -x "$SRC_AVX2_BIN" ]; then
    cp -a "$SRC_AVX2_BIN" "$STAGED_AVX2"
    strip "$STAGED_AVX2"
    chmod 755 "$STAGED_AVX2"
else
    cp -a "$STAGED_BIN" "$STAGED_AVX2"
fi
mv -f "$STAGED_BIN" "$TARGET_DIR/bin/do-not-directly-run-wolfviewer-bin"
mv -f "$STAGED_AVX2" "$TARGET_DIR/bin/do-not-directly-run-wolfviewer-bin-avx2"

# 5. Verify installed store + WolfCore + BOTH installed binaries.
python3 "$REPO_ROOT/scripts/spv_store_check.py" \
    "$TARGET_DIR/app_settings/shaders/spv" \
    --wolfcore-dir "$WOLFCORE_DIR" \
    --shader-check "$REPO_ROOT/scripts/shader_check.py" \
    --shaders-dir "$TARGET_DIR/app_settings/shaders" \
    --binary "$TARGET_DIR/bin/do-not-directly-run-wolfviewer-bin" \
    --binary "$TARGET_DIR/bin/do-not-directly-run-wolfviewer-bin-avx2"

echo "Local install sync verified: $TARGET_DIR"
