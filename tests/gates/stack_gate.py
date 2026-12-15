#!/usr/bin/env python3
"""Gate: core-2 reachable stack. Everything the second core can run (synth.c voices_job -> voice_block -> every
instrument's render(), and what those call) is found from the LLVM call graph of a -O2 build of core/*.c, and the
frame sizes come from clang's -fstack-usage. The reported figure is the deepest call chain: the sum of the frames
along the worst path (indirect calls are assumed to reach every function whose address is taken in a constant
table, i.e. every instrument's render, plus functions passed as callbacks).

Host frame sizes are a PROXY for the device's (JieLi pi32v2 gcc): relative changes are exact, absolutes are not.
Limit: 2000 bytes (blueprint 6). Usage: stack_gate.py [--limit N] [--entry NAME]
Output lines follow tests/gates/gate_common.h."""
import argparse, glob, os, re, subprocess, sys, tempfile

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
ap = argparse.ArgumentParser()
ap.add_argument("--limit", type=int, default=2000)
ap.add_argument("--entry", default="voices_job")
ap.add_argument("--indirect-suffix", default="_render",
                help="indirect calls on the core-2 path are the instrument callbacks: only functions with this suffix "
                     "(and the same signature) are assumed reachable through them")
ap.add_argument("--cc", default=os.environ.get("CC", "clang"))
args = ap.parse_args()

CFLAGS = ["-std=gnu99", "-O2", "-ffp-contract=off", "-w"]
tmp = os.path.join(ROOT, "build", "gates", "stk"); os.makedirs(tmp, exist_ok=True)
frames, calls, addr_taken, defined, sig = {}, {}, set(), {}, {}   # per (file,name)

for src in sorted(glob.glob(os.path.join(ROOT, "core", "*.c"))):
    base = os.path.basename(src)[:-2]
    obj, ll = os.path.join(tmp, base + ".o"), os.path.join(tmp, base + ".ll")
    subprocess.run([args.cc, *CFLAGS, "-fstack-usage", "-c", src, "-o", obj], check=True)
    subprocess.run([args.cc, *CFLAGS, "-S", "-emit-llvm", src, "-o", ll], check=True)
    su = os.path.join(tmp, base + ".su")
    if not os.path.exists(su):
        su = obj[:-2] + ".su"
    for line in (open(su) if os.path.exists(su) else []):
        m = re.match(r".*:\d+:(\S+)\t(\d+)\t(\w+)", line)
        if m:
            frames[(base, m.group(1))] = int(m.group(2))
    cur = None
    for line in open(ll):
        m = re.match(r"define\s+(.*?)@([\w.$]+)\(", line)
        if m:
            cur = (base, m.group(2))
            defined[cur] = "internal" in m.group(1) or "private" in m.group(1)
            sig[cur] = tuple(a.split()[0] for a in line[line.index("(") + 1:line.rindex(")")].split(",") if a.strip())
            calls.setdefault(cur, set())
            continue
        if line.startswith("}"):
            cur = None
            continue
        if cur:
            for mm in re.finditer(r"call\b[^@\n]*@([\w.$]+)\(", line):
                calls[cur].add(mm.group(1))
            mi = re.search(r"call [^@\n]*%\w+\((.*)\)", line)
            if mi:
                args_t = tuple(a.split()[0] for a in re.split(r",\s*(?![^()]*\))", mi.group(1)) if a.strip())
                calls[cur].add("*indirect*" + ",".join(args_t))
            if "call " not in line:                   # an address taken in code (callback passed along)
                for mm in re.finditer(r"@([\w.$]+)", line):
                    addr_taken.add((base, mm.group(1)))
        else:
            if line.startswith("@") and ("constant" in line or "global" in line):   # tables: InstDef structs
                for mm in re.finditer(r"@([\w.$]+)", line.split("=", 1)[1] if "=" in line else ""):
                    addr_taken.add((base, mm.group(1)))

# resolve names to (file,name): prefer same file (statics), else the unique non-internal definition elsewhere
ext = {}
for (f, n), internal in defined.items():
    if not internal:
        ext[n] = (f, n)
def resolve(f, n):
    if (f, n) in defined:
        return (f, n)
    return ext.get(n)

# indirect targets: every defined function whose address is taken somewhere
indirect = set()
for (f, n) in addr_taken:
    r = resolve(f, n)
    if r and r in defined:
        indirect.add(r)

entry = next((k for k in defined if k[1] == args.entry), None)
if not entry:
    print(f"FAIL stack:entry_not_found {args.entry}=1")
    sys.exit(0)

sys.setrecursionlimit(10000)
memo, onpath = {}, set()
def depth(k):
    if k in memo:
        return memo[k]
    if k in onpath:
        return (0, [k[1] + "(recursion)"])
    onpath.add(k)
    best = (0, [])
    for c in calls.get(k, ()):
        if c.startswith("*indirect*"):
            want = tuple(c[10:].split(",")) if c[10:] else ()
            targets = [t for t in indirect if sig.get(t) == want and t[1].endswith(args.indirect_suffix)]
        else:
            targets = [resolve(k[0], c)] if resolve(k[0], c) else []
        for t in targets:
            if t == k:
                continue
            d = depth(t)
            if d[0] > best[0]:
                best = d
    onpath.discard(k)
    # (an inlined-away function has no frame entry: 0)
    res = (frames.get(k, 0) + best[0], [k[1]] + best[1])
    memo[k] = res
    return res

tot, path = depth(entry)
print(f"INFO stack:path {' > '.join(path)}")
n_reach = len({k for k in memo})
print(f"INFO stack:functions_visited {n_reach}")
# per-instrument render frames, for the reference table
for k in sorted(defined):
    if k[1].endswith("_render") and k[0].startswith("inst_"):
        d = depth(k)
        print(f"INFO stack:{k[0][5:].upper()}_render chain_bytes={d[0]} frame={frames.get(k, 0)}")
ok = tot < args.limit
print(f"{'PASS' if ok else 'FAIL'} stack:core2_reachable bytes={tot}")
