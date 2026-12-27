#!/usr/bin/env python3
"""BS.1770-4 K-weighted offline calibrator & CI checker for bobOS V08.

Usage:
  python3 -I tools/cal_levels.py --check          # compile & run strict CI loudness gate
  python3 -I tools/cal_levels.py --calibrate      # iteratively calibrate DRUMS, BASS, SYNTH, SAMPLER
"""
import math, os, re, subprocess, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIN = "/tmp/v08_cal_probe"

def build_probe():
    core = sorted(os.path.join(ROOT, "core", f) for f in os.listdir(os.path.join(ROOT, "core")) if f.endswith(".c"))
    cc = os.environ.get("CC", "cc")
    cmd = [cc, "-std=c99", "-O2", "-ffp-contract=off", "-DH1_FUZZ", "-I" + os.path.join(ROOT, "core"), "-DPLAT_HOST",
           os.path.join(ROOT, "tests", "v08_cal_probe.c")] + core + ["-lm", "-o", BIN]
    subprocess.run(cmd, check=True)

def run_probe(check=False):
    args = [BIN, "--check"] if check else [BIN]
    r = subprocess.run(args, capture_output=True, text=True)
    return r.returncode, r.stdout, r.stderr

def parse_probe(out):
    drums, bass, synth, smpl = {}, {}, {}, {}
    summary = ""
    for line in out.splitlines():
        if line.startswith("DRUM "):
            m = re.match(r"DRUM\s+(\d+)\s+(\d+)\s+(.+?)\s+lvl=\s*\d+\s+lufs=\s*([-\d.]+)\s+tgt=\s*([-\d.]+)\s+diff=\s*([+\-\d.]+)\s+pk=\s*([-\d.]+)\s+cap=\s*([-\d.]+)", line)
            if m:
                drums[(int(m.group(1)), int(m.group(2)))] = (float(m.group(4)), float(m.group(5)), float(m.group(7)), float(m.group(8)), m.group(3).strip())
        elif line.startswith("BASS "):
            m = re.match(r"BASS\s+(\d+)\s+(.+?)\s+lvl=\s*\d+\s+lufs=\s*([-\d.]+)\s+tgt=\s*([-\d.]+)\s+diff=\s*([+\-\d.]+)\s+pk=\s*([-\d.]+)\s+cap=\s*([-\d.]+)", line)
            if m:
                d0 = d100 = None
                m2 = re.search(r"d0=\s*([-\d.]+)/\s*([-\d.]+)\s+d100=\s*([-\d.]+)/\s*([-\d.]+)", line)
                if m2:
                    d0 = (float(m2.group(1)), float(m2.group(2)))
                    d100 = (float(m2.group(3)), float(m2.group(4)))
                bass[int(m.group(1))] = (float(m.group(3)), float(m.group(4)), float(m.group(6)), float(m.group(7)), m.group(2).strip(), d0, d100)
        elif line.startswith("SYNT "):
            m = re.match(r"SYNT\s+(\d+)\s+(.+?)\s+lvl=\s*\d+\s+lufs=\s*([-\d.]+)\s+tgt=\s*([-\d.]+)\s+diff=\s*([+\-\d.]+)\s+pk=\s*([-\d.]+)\s+cap=\s*([-\d.]+)", line)
            if m:
                synth[int(m.group(1))] = (float(m.group(3)), float(m.group(4)), float(m.group(6)), float(m.group(7)), m.group(2).strip())
        elif line.startswith("SMPL "):
            m = re.match(r"SMPL\s+(\d+)\s+(.+?)\s+lvl=\s*\d+\s+lufs=\s*([-\d.]+)\s+tgt=\s*([-\d.]+)\s+diff=\s*([+\-\d.]+)\s+pk=\s*([-\d.]+)\s+cap=\s*([-\d.]+)", line)
            if m:
                smpl[int(m.group(1))] = (float(m.group(3)), float(m.group(4)), float(m.group(6)), float(m.group(7)), m.group(2).strip())
        elif line.startswith("CAL_SUMMARY"):
            summary = line
    return drums, bass, synth, smpl, summary

def step_factor(lufs, tgt, pk, cap):
    # Desired dB shift, clamped so peak stays under cap - 0.15 dB
    db = min(tgt - lufs, (cap - 0.15) - pk)
    # Clamp single-pass step for stability
    db = max(-18.0, min(18.0, db))
    return 10.0 ** (db / 20.0)

def update_drums(drums):
    path = os.path.join(ROOT, "core", "drums.c")
    txt = open(path).read()
    banks = [(1, "KICK"), (2, "SNARE"), (3, "CLAP"), (4, "HATS"), (5, "CYMBAL"), (6, "TOM"), (7, "PERC")]
    for inst, bname in banks:
        pat = rf"(static const DrumAlgo {bname}\[\] = \{{)(.*?)(\n\}};)"
        m = re.search(pat, txt, re.S)
        assert m, bname
        body = m.group(2)
        idx = [0]
        def repl(lm):
            a = idx[0]
            idx[0] += 1
            lufs, tgt, pk, cap, _ = drums[(inst, a)]
            old = float(lm.group(2))
            new = max(0.05, min(36.0, old * step_factor(lufs, tgt, pk, cap)))
            return f"{lm.group(1)}{new:.2f}f{lm.group(3)}"
        # Match: {"NAME", DRS_*, num, cost, flags, drv, typ, pic, GAINf, {
        body2 = re.sub(r'(\{"[^"]+",\s*DRS_[A-Z0-9]+,\s*\d+,\s*\d+,\s*[^,]+,\s*\d+,\s*\d+,\s*\d+,\s*)([\d.]+)f(,\s*\{)', repl, body)
        txt = txt[:m.start(2)] + body2 + txt[m.end(2):]
    open(path, "w").write(txt)

def update_bass(bass):
    # Read bv_order from bass_voice.c to map algo 16..36 -> bv index 0..20
    bv_txt = open(os.path.join(ROOT, "core", "bass_voice.c")).read()
    m_ord = re.search(r"uint8_t bv_order\[BASS_NVOX\] = \{([^}]+)\}", bv_txt)
    bv_order = [int(x.strip().rstrip("u")) for x in m_ord.group(1).split(",") if x.strip()]

    path = os.path.join(ROOT, "core", "mach_303.c")
    txt = open(path).read()

    # 1. G303[BASS_N303] H1_HOT (leave G303[0] = 1.41f exact, adjust 1..5!)
    m_g = re.search(r"(static const f32 G303\[BASS_N303\] H1_HOT = \{)([^}]+)(\};)", txt)
    vals = [float(x.strip().rstrip("f")) for x in m_g.group(2).split(",")]
    for a in range(1, 6):
        lufs, tgt, pk, cap, _, _, _ = bass[a]
        vals[a] = max(0.2, min(8.0, vals[a] * step_factor(lufs, tgt, pk, cap)))
    g_str = ", ".join(f"{v:.2f}f" for v in vals)
    txt = txt[:m_g.start(2)] + g_str + txt[m_g.end(2):]

    # 2. PRE_G[BASS_NPRE][2] H1_HOT (algos 6..15): calibrate g[0] from DRIVE=0 and g[1] from DRIVE=100!
    m_pre = re.search(r"(static const f32 PRE_G\[BASS_NPRE\]\[2\] H1_HOT = \{\n)(.*?)(\n\};)", txt, re.S)
    pairs = re.findall(r"\{([\d.]+)f,\s*([\d.]+)f\}", m_pre.group(2))
    assert len(pairs) == 10, len(pairs)
    new_pairs = []
    for i, (g0_s, g1_s) in enumerate(pairs):
        a = 6 + i
        lufs, tgt, pk, cap, _, d0, d100 = bass[a]
        g0_old, g1_old = float(g0_s), float(g1_s)
        if d0 and d100:
            g0 = max(0.3, min(8.0, g0_old * step_factor(d0[0], tgt, d0[1], cap)))
            g1 = max(0.3, min(8.0, g1_old * step_factor(d100[0], tgt, d100[1], cap)))
        else:
            f = step_factor(lufs, tgt, pk, cap)
            g0, g1 = g0_old * f, g1_old * f
        new_pairs.append(f"{{{g0:.2f}f, {g1:.2f}f}}")
    pre_s = "    " + ", ".join(new_pairs[:5]) + ",\n    " + ", ".join(new_pairs[5:]) + ","
    txt = txt[:m_pre.start(2)] + pre_s + txt[m_pre.end(2):]

    # 3. BG[21] H1_HOT (indexed by bv index = bv_order[algo - 16])
    m_bg = re.search(r"(static const f32 BG\[BV_N\] H1_HOT = \{\n)(.*?)(\n\};)", txt, re.S)
    bg = [float(x.strip().rstrip("f")) for x in re.findall(r"[\d.]+f", m_bg.group(2))]
    assert len(bg) == 21
    for pos, bv in enumerate(bv_order):
        a = 16 + pos
        lufs, tgt, pk, cap, _, _, _ = bass[a]
        bg[bv] = max(0.15, min(12.0, bg[bv] * step_factor(lufs, tgt, pk, cap)))
    bg_s = ("    " + ", ".join(f"{v:.2f}f" for v in bg[:13]) + ",\n"
            "    " + ", ".join(f"{v:.2f}f" for v in bg[13:]) + ",")
    txt = txt[:m_bg.start(2)] + bg_s + txt[m_bg.end(2):]
    open(path, "w").write(txt)

def update_synth(synth):
    path = os.path.join(ROOT, "core", "mach_synth.c")
    txt = open(path).read()
    # Update SPRE cal column ONLY outside #if SYN_EXACT blocks (keep SYN_EXACT verbatim!)
    lines = txt.splitlines(True)
    in_spre = False
    in_exact = False
    algo = 0
    out_lines = []
    for ln in lines:
        if "static const SynPre SPRE" in ln:
            in_spre = True
        if in_spre:
            if ln.strip() == "#if SYN_EXACT":
                in_exact = True
            elif ln.strip() == "#else":
                in_exact = False
            elif ln.strip() == "#endif":
                in_exact = False
            elif ln.strip() == "};":
                in_spre = False
            elif not in_exact and re.match(r'\s*\{"[^"]+",\s*SYNK_', ln):
                lufs, tgt, pk, cap, _ = synth[algo]
                m = re.search(r'(,\s*)([\d.]+)f(\},)\s*$', ln)
                assert m, ln
                old = float(m.group(2))
                new = max(0.05, min(12.0, old * step_factor(lufs, tgt, pk, cap)))
                ln = ln[:m.start(2)] + f"{new:.2f}" + ln[m.end(2):]
                algo += 1
        out_lines.append(ln)
    assert algo == 16, f"expected 16 SPRE rows, got {algo}"
    open(path, "w").write("".join(out_lines))

def update_sampler(smpl):
    path = os.path.join(ROOT, "core", "mach_dtsmp.c")
    txt = open(path).read()
    m = re.search(r"(static const int8_t SCW_TRIM\[SCW_COUNT\] = \{\n)(.*?)(\n\};)", txt, re.S)
    cur = [int(x) for x in re.findall(r"-?\d+", m.group(2))]
    assert len(cur) == 32
    for a in range(32):
        lufs, tgt, pk, cap, _ = smpl[a]
        db = min(tgt - lufs, (cap - 0.15) - pk)
        steps = int(round(db * 2.0))
        cur[a] = max(-24, min(24, cur[a] + steps))
    s = ("    " + ", ".join(f"{v:3d}" for v in cur[:16]) + ",\n"
         "    " + ", ".join(f"{v:3d}" for v in cur[16:]) + ",")
    txt = txt[:m.start(2)] + s + txt[m.end(2):]
    open(path, "w").write(txt)

def main():
    mode = sys.argv[1] if len(sys.argv) > 1 else "--check"
    if mode == "--check":
        build_probe()
        rc, out, err = run_probe(check=True)
        for ln in out.splitlines():
            if "FAIL" in ln or ln.startswith("JUNO mean") or ln.startswith("CAL_SUMMARY"):
                print(ln)
        sys.exit(rc)
    elif mode == "--calibrate":
        for p in range(1, 5):
            build_probe()
            rc, out, err = run_probe(check=False)
            drums, bass, synth, smpl, summary = parse_probe(out)
            print(f"Pass {p}: {summary}")
            if "fails=0" in summary:
                break
            update_drums(drums)
            update_bass(bass)
            update_synth(synth)
            update_sampler(smpl)
        build_probe()
        rc, out, err = run_probe(check=True)
        for ln in out.splitlines():
            if "FAIL" in ln or ln.startswith("JUNO mean") or ln.startswith("CAL_SUMMARY"):
                print(ln)
        sys.exit(rc)

if __name__ == "__main__":
    main()
