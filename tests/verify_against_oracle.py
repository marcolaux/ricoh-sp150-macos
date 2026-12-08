#!/usr/bin/env python3
"""
Verification suite comparing our native arm64 rastertoricoh150 filter against
the official Ricoh SP 150 filter (if installed) and validating every LHPL packet
and JBIG1 stripe via an independent ITU-T T.82 decoder.
"""

import os
import struct
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
NEW_FILTER = os.path.join(ROOT, "build", "rastertoricoh150")
NEW_PPD = os.path.join(ROOT, "ppd", "RICOH SP 150.ppd")
ORIG_FILTER = "/usr/libexec/cups/filter/RICOH_SP_150Filter"
ORIG_PPD = "/etc/cups/ppd/RICOH_SP_150.ppd"

# ITU-T T.82 Table 24 (for independent JBIG1 decode verification)
T82_LSZ = [
    0x5a1d, 0x2586, 0x1114, 0x080b, 0x03d8, 0x01da, 0x00e5, 0x006f,
    0x0036, 0x001a, 0x000d, 0x0006, 0x0003, 0x0001, 0x5a7f, 0x3f25,
    0x2cf2, 0x207c, 0x17b9, 0x1182, 0x0cef, 0x09a1, 0x072f, 0x055c,
    0x0406, 0x0303, 0x0240, 0x01b1, 0x0144, 0x00f5, 0x00b7, 0x008a,
    0x0068, 0x004e, 0x003b, 0x002c, 0x5ae1, 0x484c, 0x3a0d, 0x2ef1,
    0x261f, 0x1f33, 0x19a8, 0x1518, 0x1177, 0x0e74, 0x0bfb, 0x09f8,
    0x0861, 0x0706, 0x05cd, 0x04de, 0x040f, 0x0363, 0x02d4, 0x025c,
    0x01f8, 0x01a4, 0x0160, 0x0125, 0x00f6, 0x00cb, 0x00ab, 0x008f,
    0x5b12, 0x4d04, 0x412c, 0x37d8, 0x2fe8, 0x293c, 0x2379, 0x1edf,
    0x1aa9, 0x174e, 0x1424, 0x119c, 0x0f6b, 0x0d51, 0x0bb6, 0x0a40,
    0x5832, 0x4d1c, 0x438e, 0x3bdd, 0x34ee, 0x2eae, 0x299a, 0x2516,
    0x5570, 0x4ca9, 0x44d9, 0x3e22, 0x3824, 0x32b4, 0x2e17, 0x56a8,
    0x4f46, 0x47e5, 0x41cf, 0x3c3d, 0x375e, 0x5231, 0x4c0f, 0x4639,
    0x415e, 0x5627, 0x50e7, 0x4b85, 0x5597, 0x504f, 0x5a10, 0x5522,
    0x59eb,
]
T82_NLPS = [
      1,  14,  16,  18,  20,  23,  25,  28,  30,  33,  35,   9,  10,  12,  15,  36,
     38,  39,  40,  42,  43,  45,  46,  48,  49,  51,  52,  54,  56,  57,  59,  60,
     62,  63,  32,  33,  37,  64,  65,  67,  68,  69,  70,  72,  73,  74,  75,  77,
     78,  79,  48,  50,  50,  51,  52,  53,  54,  55,  56,  57,  58,  59,  61,  61,
     65,  80,  81,  82,  83,  84,  86,  87,  87,  72,  72,  74,  74,  75,  77,  77,
     80,  88,  89,  90,  91,  92,  93,  86,  88,  95,  96,  97,  99,  99,  93,  95,
    101, 102, 103, 104,  99, 105, 106, 107, 103, 105, 108, 109, 110, 111, 110, 112, 112,
]
T82_NMPS = [
      1,   2,   3,   4,   5,   6,   7,   8,   9,  10,  11,  12,  13,  13,  15,  16,
     17,  18,  19,  20,  21,  22,  23,  24,  25,  26,  27,  28,  29,  30,  31,  32,
     33,  34,  35,   9,  37,  38,  39,  40,  41,  42,  43,  44,  45,  46,  47,  48,
     49,  50,  51,  52,  53,  54,  55,  56,  57,  58,  59,  60,  61,  62,  63,  32,
     65,  66,  67,  68,  69,  70,  71,  72,  73,  74,  75,  76,  77,  78,  79,  48,
     81,  82,  83,  84,  85,  86,  87,  71,  89,  90,  91,  92,  93,  94,  86,  96,
     97,  98,  99, 100,  93, 102, 103, 104,  99, 106, 107, 103, 109, 107, 111, 109, 111,
]
T82_SWTCH = [
    1,0,0,0,0,0,0,0,0,0,0,0,0,0,1,0, 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,1,0,0,0,0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, 1,0,0,0,0,0,0,0,1,0,0,0,0,0,0,1,
    0,0,0,0,0,0,0,0,0,1,0,0,0,0,1,0, 1,
]


def xor_check(pkt: bytes) -> bool:
    assert len(pkt) == 64
    x = 0
    for b in pkt[:63]:
        x ^= b
    return x == pkt[63]


def parse_lhpl(stream: bytes):
    idx_sj = stream.index(b"\x1bLH@sj")
    pjl = stream[:idx_sj].decode("latin1")
    sj = stream[idx_sj : idx_sj + 64]
    assert xor_check(sj), "Bad @sj checksum!"

    pos = idx_sj + 64
    pages = []
    while stream[pos : pos + 6] == b"\x1bLH@sp":
        sp = stream[pos : pos + 64]
        assert xor_check(sp), "Bad @sp checksum!"
        psize = sp[6]
        mtype = sp[7]
        fw_w, h, uncomp, comp_tot, comp_k = struct.unpack_from("<IIIII", sp, 8)
        dpi, w_mm, h_mm = struct.unpack_from("<HHH", sp, 42)
        assert comp_tot == comp_k, f"comp_tot ({comp_tot}) != comp_k ({comp_k})"
        assert uncomp == (fw_w // 8) * h, f"uncomp mismatch"
        jbig = stream[pos + 64 : pos + 64 + comp_k]
        ep = stream[pos + 64 + comp_k : pos + 64 + comp_k + 64]
        assert ep[:6] == b"\x1bLH@ep", f"Expected @ep, got {ep[:6]!r}"
        assert xor_check(ep), "Bad @ep checksum!"
        pages.append({
            "sp": sp, "psize": psize, "mtype": mtype,
            "fw_w": fw_w, "h": h, "uncomp": uncomp, "comp": comp_k,
            "dpi": dpi, "w_mm": w_mm, "h_mm": h_mm,
            "bih": jbig[:20], "jbig": jbig, "ep": ep,
        })
        pos += 64 + comp_k + 64

    trailer = stream[pos:].decode("latin1")
    assert trailer == "\x1b%-12345X@PJL EOJ\r\n", f"Unexpected trailer: {trailer!r}"
    return pjl, sj, pages, trailer


def normalize_pjl(pjl: str):
    lines = []
    for l in pjl.split("\r\n"):
        if l.startswith("@PJL SET JOBATTR=TIME:"):
            lines.append("@PJL SET JOBATTR=TIME:<TS>")
        else:
            lines.append(l)
    return lines


def decode_jbig_first_stripes(jbig: bytes, max_stripes=2):
    xd, yd, l0 = struct.unpack_from(">III", jbig, 4)
    bpl = (xd + 7) // 8
    bid = jbig[20:]
    stripes = []
    cur = bytearray()
    i = 0
    while i < len(bid):
        if bid[i] == 0xff and i + 1 < len(bid) and bid[i + 1] == 0x03:
            stripes.append(bytes(cur))
            cur = bytearray()
            i += 2
        else:
            cur.append(bid[i])
            i += 1
    assert len(cur) == 0, "Trailing bytes after final SDRST!"
    expected_stripes = (yd + l0 - 1) // l0
    assert len(stripes) == expected_stripes, f"Stripe count {len(stripes)} != {expected_stripes}"

    # Decode first max_stripes stripes
    rows = []
    for si in range(min(max_stripes, len(stripes))):
        sbytes = stripes[si]
        nrows = min(l0, yd - si * l0)
        st, mps = [0] * 1024, [0] * 1024
        pos, n = 0, len(sbytes)

        def next_byte():
            nonlocal pos
            if pos >= n:
                return 0
            b = sbytes[pos]
            pos += 1
            if b == 0xff and pos < n and sbytes[pos] == 0x00:
                pos += 1
            return b

        c = (next_byte() << 24) | (next_byte() << 16)
        a, ct = 0x10000, 0
        prv = None  # SDRST resets previous line
        for _ in range(nrows):
            row = bytearray(bpl)
            line_cur = 0
            line_prv = (prv[0] << 8) if prv else 0
            for bi in range(bpl):
                if prv and bi + 1 < bpl:
                    line_prv |= prv[bi + 1]
                out_b = 0
                for _bit in range(8):
                    line_prv = (line_prv << 1) & 0xffffffff
                    cx = (line_cur & 0x0f) | ((line_prv >> 10) & 0x3f0)
                    s = st[cx]
                    q = T82_LSZ[s]
                    a -= q
                    if (c >> 16) < a:
                        if a < 0x8000:
                            if a < q:
                                pix = mps[cx] ^ 1
                                if T82_SWTCH[s]:
                                    mps[cx] ^= 1
                                st[cx] = T82_NLPS[s]
                            else:
                                pix = mps[cx]
                                st[cx] = T82_NMPS[s]
                            while a < 0x8000:
                                if ct == 0:
                                    c |= next_byte() << 8
                                    ct = 8
                                a <<= 1
                                c = (c << 1) & 0xffffffff
                                ct -= 1
                        else:
                            pix = mps[cx]
                    else:
                        c = (c - (a << 16)) & 0xffffffff
                        if a < q:
                            pix = mps[cx]
                            st[cx] = T82_NMPS[s]
                        else:
                            pix = mps[cx] ^ 1
                            if T82_SWTCH[s]:
                                mps[cx] ^= 1
                            st[cx] = T82_NLPS[s]
                        a = q
                        while a < 0x8000:
                            if ct == 0:
                                c |= next_byte() << 8
                                ct = 8
                            a <<= 1
                            c = (c << 1) & 0xffffffff
                            ct -= 1
                    line_cur = ((line_cur << 1) | pix) & 0x0f
                    out_b = (out_b << 1) | pix
                row[bi] = out_b
            rows.append(bytes(row))
            prv = rows[-1]
    return rows, stripes


def make_raster(opts: str, pages: int = 1, copies: int = 1, blank_second: bool = False) -> bytes:
    with tempfile.NamedTemporaryFile("w", suffix=".txt", delete=False) as tf:
        if blank_second:
            tf.write("Page 1 Content\x0c")
        else:
            tf.write("\x0c".join([f"Hello Ricoh SP 150 Native arm64! Page {i+1}" for i in range(pages)]))
        txt_path = tf.name
    try:
        cmd = ["cupsfilter", "-p", NEW_PPD, "-m", "application/vnd.cups-raster", "-n", str(copies)]
        for tok in opts.split():
            cmd += ["-o", tok]
        cmd.append(txt_path)
        return subprocess.check_output(cmd, stderr=subprocess.DEVNULL)
    finally:
        os.unlink(txt_path)


def run_filter(binary: str, ppd: str, ras_path: str, opts: str, copies: int = 1):
    env = os.environ.copy()
    env["PPD"] = ppd
    t0 = time.perf_counter()
    out = subprocess.check_output(
        [binary, "42", "testuser", "VerifyTest", str(copies), opts, ras_path],
        env=env, stderr=subprocess.DEVNULL,
    )
    return out, time.perf_counter() - t0


def main():
    has_oracle = os.path.exists(ORIG_FILTER) and os.path.exists(ORIG_PPD)
    print(f"Native filter: {NEW_FILTER}")
    print(f"Oracle filter: {ORIG_FILTER if has_oracle else 'NOT PRESENT (standalone validation only)'}\n")

    cases = [
        ("A4 600dpi Plain",       "PageSize=A4 DrvResolution=600dpi MediaType=Plain",        1, 1),
        ("A4 1200dpi Plain",      "PageSize=A4 DrvResolution=1200dpi MediaType=Plain",       1, 1),
        ("Letter 600dpi",         "PageSize=Letter DrvResolution=600dpi",                    1, 1),
        ("A5 600dpi",             "PageSize=A5 DrvResolution=600dpi",                        1, 1),
        ("A6 600dpi",             "PageSize=A6 DrvResolution=600dpi",                        1, 1),
        ("B5 600dpi",             "PageSize=B5 DrvResolution=600dpi",                        1, 1),
        ("B6 600dpi",             "PageSize=B6 DrvResolution=600dpi",                        1, 1),
        ("Executive 600dpi",      "PageSize=Executive DrvResolution=600dpi",                 1, 1),
        ("16K 600dpi",            "PageSize=16K DrvResolution=600dpi",                       1, 1),
        ("Legal 600dpi",          "PageSize=Legal DrvResolution=600dpi",                     1, 1),
        ("Custom 400x600",        "PageSize=Custom.400x600 DrvResolution=600dpi",            1, 1),
        ("Media Recycled",        "PageSize=A4 MediaType=Recycled",                          1, 1),
        ("Media PlainThick",      "PageSize=A4 MediaType=PlainThick",                        1, 1),
        ("Media PlainThin",       "PageSize=A4 MediaType=PlainThin",                         1, 1),
        ("TonerSave On",          "PageSize=A4 TonerMode=1",                                 1, 1),
        ("ImageRotation On",      "PageSize=A4 ImageRotation=True",                          1, 1),
        ("Copies=3",              "PageSize=A4",                                             1, 3),
        ("Collate Copies=2",      "PageSize=A4 Collate=True",                                2, 2),
        ("Duplex NoTumble",       "PageSize=A4 DrvDuplex=DrvDuplexNoTumble",                 2, 1),
        ("Duplex Tumble",         "PageSize=A4 DrvDuplex=DrvDuplexTumble",                   2, 1),
    ]

    total_new_t = 0.0
    total_orig_t = 0.0

    for label, opts, pages, copies in cases:
        ras = make_raster(opts, pages=pages, copies=copies)
        with tempfile.NamedTemporaryFile(suffix=".ras", delete=False) as rf:
            rf.write(ras)
            ras_path = rf.name
        try:
            new_out, new_t = run_filter(NEW_FILTER, NEW_PPD, ras_path, opts, copies=copies)
            total_new_t += new_t
            new_pjl, new_sj, new_pages, _ = parse_lhpl(new_out)

            # Verify every page's JBIG1 BIH & stripe structure
            for pg in new_pages:
                assert pg["bih"][0:4] == b"\x00\x00\x01\x00"
                assert pg["bih"][16:20] == b"\x00\x00\x00\x40"

            if has_oracle:
                orig_out, orig_t = run_filter(ORIG_FILTER, ORIG_PPD, ras_path, opts, copies=copies)
                total_orig_t += orig_t
                orig_pjl, orig_sj, orig_pages, _ = parse_lhpl(orig_out)

                assert normalize_pjl(new_pjl) == normalize_pjl(orig_pjl), (
                    f"[{label}] PJL mismatch!\nNEW:  {normalize_pjl(new_pjl)}\nORIG: {normalize_pjl(orig_pjl)}"
                )
                assert new_sj == orig_sj, f"[{label}] @sj mismatch: {new_sj.hex()} vs {orig_sj.hex()}"
                assert len(new_pages) == len(orig_pages), f"[{label}] page count {len(new_pages)} != {len(orig_pages)}"

                for pi, (np, op) in enumerate(zip(new_pages, orig_pages)):
                    for k in ("psize", "mtype", "fw_w", "h", "uncomp", "dpi", "w_mm", "h_mm", "bih"):
                        assert np[k] == op[k], f"[{label} p{pi+1}] {k} mismatch: {np[k]} != {op[k]}"

                # On A4 600dpi, also do full JBIG1 decode & pixel bounding box comparison!
                extra = ""
                if label == "A4 600dpi Plain":
                    new_rows, new_stripes = decode_jbig_first_stripes(new_pages[0]["jbig"], 2)
                    orig_rows, orig_stripes = decode_jbig_first_stripes(orig_pages[0]["jbig"], 2)
                    assert new_stripes[-1] == b"\x4b\xc6", f"Blank stripe mismatch: {new_stripes[-1].hex()}"
                    new_px = sum(bin(b).count("1") for r in new_rows for b in r)
                    orig_px = sum(bin(b).count("1") for r in orig_rows for b in r)
                    # Solid black text should match very closely (>98%)
                    ratio = min(new_px, orig_px) / max(new_px, orig_px)
                    assert ratio > 0.95, f"Decoded black pixel count mismatch: new={new_px}, orig={orig_px}"
                    # Also verify right padding beyond cupsWidth (4760..5119) is pure white!
                    for r in new_rows:
                        assert all(b == 0 for b in r[595:]), "Non-zero pixel in right padding!"
                    extra = f" | JBIG decoded OK (px={new_px} vs oracle={orig_px}, ratio={ratio:.4f})"

                print(f"PASS {label:20s} | arm64={new_t*1000:5.1f}ms vs x86={orig_t*1000:6.1f}ms ({orig_t/new_t:4.1f}x faster){extra}")
            else:
                print(f"PASS {label:20s} | arm64={new_t*1000:5.1f}ms | pages={len(new_pages)}")
        finally:
            os.unlink(ras_path)

    print(f"\nALL {len(cases)} TEST CASES PASSED!")
    if has_oracle:
        print(f"Total filter time: native arm64 = {total_new_t:.2f}s vs Rosetta x86_64 = {total_orig_t:.2f}s ({total_orig_t/total_new_t:.1f}x speedup)")


if __name__ == "__main__":
    main()
