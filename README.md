# RICOH SP 150 / SP 150w — Native Apple Silicon (`arm64`) CUPS Driver for macOS

A clean-room, open-source, zero-dependency **Universal (`arm64` + `x86_64`)** replacement for Ricoh's legacy 2019 SP 150 macOS driver (`RICOH SP 150 Installer.pkg`).

## Why the Official Driver Breaks on Modern macOS

1. **No `arm64` binary:** Ricoh's `RICOH_SP_150Filter.app` and `RICOH SP 150cl.dylib` are `x86_64`/`i386`/`ppc` only and depend on Rosetta 2 (which Apple is deprecating).
2. **SIP-blocked install path:** Ricoh's installer tries to write into `/usr/libexec/cups/filter`, which fails on modern macOS.
3. **Broken PPD files:** The official `RICOH SP 150.ppd` fails `cupstestppd` due to an overlong (>80-byte) Bengali translation string on line 2750, dozens of invalid `*UIConstraints` referencing nonexistent options, and a broken `*cupsFilter` reference to `RICOH_SP_150Filter.app`.
4. **Legacy dependencies:** Links against deprecated `libcupsimage.2.dylib`, `libcrypto.0.9.7.dylib`, `libgcc_s.1.dylib`, and an x86_64-only `TonerSupplyToolSP 150.app`.

## What This Driver Does Instead

- **Native Universal binary (`arm64` + `x86_64`):** Pure C11, linking **only** `/usr/lib/libSystem.B.dylib`. No Rosetta 2, no `libcups`/`libcupsimage`, no proprietary Ricoh dylib.
- **Exact Ricoh LHPL wire protocol:** Emits the exact PJL job headers, 64-byte `@sj` / `@sp` / `@ep` binary packets with XOR checksums, and ITU-T T.82 JBIG1 (`LRLTWO`, 128-line `SDRST` stripes) streams expected by the Ricoh SP 150 / SP 150w firmware.
- **SIP-safe installation:** Installs solely into `/Library/Printers/RICOH/Filters/rastertoricoh150` and `/Library/Printers/PPDs/Contents/Resources/`.
- **Clean PPDs:** Both `RICOH SP 150.ppd` and `RICOH SP 150w.ppd` pass `cupstestppd` with 0 errors.
- **Supported features:** 600 DPI & 1200×600 DPI, all paper sizes (Letter, A4, A5, A6, B5, B6, Executive, 16K, Legal, Custom), all media types (Plain, Recycled, Thick, Thin), Toner Save Mode, Brightness & 3-band Density adjustments, 180° Image Rotation, Skip Blank Pages, Copies, Collation, and Manual Duplex.

## Build & Verify

```bash
make        # Compiles universal arm64 + x86_64 filter binary
make test   # Verifies PJL, @sj, @sp, @ep, and decoded JBIG1 against official filter
make pkg    # Builds dist/RICOH-SP-150-Native-arm64.pkg
```

## Install

### Option A: Installer Package
Open `dist/RICOH-SP-150-Native-arm64.pkg` (or run `sudo installer -pkg dist/RICOH-SP-150-Native-arm64.pkg -target /`).

*(Note: Because the package is locally built and not Apple-notarized, in Finder right-click → Open, or install via `sudo installer -pkg ... -target /`.)*

### Update an Existing Printer Queue
To switch your existing `RICOH_SP_150` queue to the new native `arm64` PPD/filter:

```bash
sudo lpadmin -p RICOH_SP_150 -P "/Library/Printers/PPDs/Contents/Resources/RICOH SP 150.ppd.gz"
```

Or in **System Settings → Printers & Scanners**, add the printer and select **"RICOH SP 150 Native arm64 v2.0"** (or **"RICOH SP 150w Native arm64 v2.0"**).
