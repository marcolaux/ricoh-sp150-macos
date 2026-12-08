#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
STAGE="$ROOT/build/pkgroot"
SCRIPTS="$ROOT/build/pkgscripts"
DIST="$ROOT/dist"

rm -rf "$STAGE" "$SCRIPTS" "$DIST"
mkdir -p \
    "$STAGE/Library/Printers/RICOH/Filters" \
    "$STAGE/Library/Printers/PPDs/Contents/Resources" \
    "$SCRIPTS" \
    "$DIST"

# 1. Native universal (arm64 + x86_64) CUPS filter
cp "$ROOT/build/rastertoricoh150" "$STAGE/Library/Printers/RICOH/Filters/rastertoricoh150"
chmod 755 "$STAGE/Library/Printers/RICOH/Filters/rastertoricoh150"

# 2. Fixed, cupstestppd-clean PPDs (gzipped per macOS convention)
gzip -9 -c "$ROOT/ppd/RICOH SP 150.ppd"  > "$STAGE/Library/Printers/PPDs/Contents/Resources/RICOH SP 150.ppd.gz"
gzip -9 -c "$ROOT/ppd/RICOH SP 150w.ppd" > "$STAGE/Library/Printers/PPDs/Contents/Resources/RICOH SP 150w.ppd.gz"
chmod 644 "$STAGE/Library/Printers/PPDs/Contents/Resources/RICOH SP 150.ppd.gz"
chmod 644 "$STAGE/Library/Printers/PPDs/Contents/Resources/RICOH SP 150w.ppd.gz"

# 3. Postinstall: enforce strict CUPS root:wheel ownership & clear quarantine
cat <<'POST' > "$SCRIPTS/postinstall"
#!/bin/sh
set -e
chown -R root:wheel /Library/Printers/RICOH/Filters
chmod 755 /Library/Printers/RICOH /Library/Printers/RICOH/Filters
chmod 755 /Library/Printers/RICOH/Filters/rastertoricoh150
chown root:wheel \
    "/Library/Printers/PPDs/Contents/Resources/RICOH SP 150.ppd.gz" \
    "/Library/Printers/PPDs/Contents/Resources/RICOH SP 150w.ppd.gz"
chmod 644 \
    "/Library/Printers/PPDs/Contents/Resources/RICOH SP 150.ppd.gz" \
    "/Library/Printers/PPDs/Contents/Resources/RICOH SP 150w.ppd.gz"
xattr -dr com.apple.quarantine /Library/Printers/RICOH/Filters/rastertoricoh150 2>/dev/null || true
launchctl kickstart -k system/org.cups.cupsd 2>/dev/null || true
exit 0
POST
chmod 755 "$SCRIPTS/postinstall"

# 4. Strip extended attributes before packaging
xattr -cr "$STAGE" 2>/dev/null || true
export COPYFILE_DISABLE=1

# 5. Build component package + product archive
pkgbuild \
    --root "$STAGE" \
    --scripts "$SCRIPTS" \
    --identifier "org.openprinting.ricoh-sp150.driver" \
    --version "2.0.0" \
    --ownership recommended \
    "$ROOT/build/component.pkg"

productbuild \
    --distribution "$ROOT/pkg/distribution.xml" \
    --package-path "$ROOT/build" \
    "$DIST/RICOH-SP-150-Native-arm64.pkg"

echo "Built: $DIST/RICOH-SP-150-Native-arm64.pkg"
ls -lh "$DIST/RICOH-SP-150-Native-arm64.pkg"
