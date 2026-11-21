#!/usr/bin/env python3
"""Map named library functions from a sibling image onto this image by normalized instruction shape.

For every name the sibling config places inside [sib_lo, sib_hi), take the first N instructions of
its body (objdump), normalize away addresses (call/jmp targets, absolute and large immediates), and
look for functions in this image's decoded function list (generated/game/x86_func_mapping.cpp)
inside [lo, hi) whose first N instructions normalize identically. Same-shaped thunks are told apart by
their direct callees: MATCH requires every direct callee body identical, recursing up to 3 levels only
to break ties (deeper XDK code drifts between versions), and the address unclaimed by any other name.
DRIFT is the XDK-version fallback: one candidate's callees >= 0.9 similar (struct offsets shifted) while
every other candidate is <= 0.6. Ambiguous or absent names are SKIP, never guessed.

usage: shape_match.py SIBLING_CONFIG SIBLING_PE LO HI SIB_LO SIB_HI [N]
"""
import re
import subprocess
import sys

cfg, sib_pe, lo, hi, slo, shi = sys.argv[1], sys.argv[2], *(int(x, 16) for x in sys.argv[3:7])
N = int(sys.argv[7]) if len(sys.argv) > 7 else 24


def disasm(pe, start, stop):
    out = subprocess.run(["objdump", "-d", "-M", "intel", f"--start-address={start:#x}", f"--stop-address={stop:#x}", pe],
                         capture_output=True, text=True).stdout
    insns = {}
    order = []
    for line in out.splitlines():
        m = re.match(r"\s+([0-9a-f]+):\t(?:[0-9a-f]{2} )+\s*\t(.*)", line)
        if m:
            a = int(m.group(1), 16)
            insns[a] = m.group(2).strip()
            order.append(a)
    return insns, order


def norm(text):
    t = re.sub(r"<[^>]*>", "", text)
    t = re.sub(r"0x[0-9a-f]{5,}", "A", t)  # addresses and big immediates (both images differ)
    return re.sub(r"\s+", " ", t).strip()


def shape(insns, order, entry):
    try:
        i = order.index(entry)
    except ValueError:
        return None
    seq = []
    for a in order[i:i + N]:
        seq.append(norm(insns[a]))
        if insns[a].startswith("ret"):
            break
    return tuple(seq)


ours_starts = sorted(int(m, 16) for m in re.findall(r"\{0x([0-9A-F]+)u,", open("generated/game/x86_func_mapping.cpp").read())
                     if lo <= int(m, 16) < hi)
our_insns, our_order = disasm("out/bmx5028.exe", lo, hi)
sib_insns, sib_order = disasm(sib_pe, slo, shi)

by_shape = {}
for s in ours_starts:
    sh = shape(our_insns, our_order, s)
    if sh:
        by_shape.setdefault(sh, []).append(s)

names = {}
for m in re.finditer(r"^(\w+)\s*=\s*(0x[0-9A-Fa-f]+)", open(cfg).read(), re.M):
    a = int(m.group(2), 16)
    if slo <= a < shi:
        names.setdefault(a, []).append(m.group(1))


def callees(insns, order, entry):
    """Direct call/jmp targets in body order, up to the first ret."""
    try:
        i = order.index(entry)
    except ValueError:
        return []
    out = []
    for a in order[i:i + 400]:
        m = re.match(r"(call|jmp)\s+(0x[0-9a-f]+)", insns[a])
        if m:
            out.append(int(m.group(2), 16))
        if insns[a].startswith("ret"):
            break
    return out


def full(insns, order, entry):
    try:
        i = order.index(entry)
    except ValueError:
        return None
    seq = []
    for a in order[i:i + 400]:
        seq.append(norm(insns[a]))
        if insns[a].startswith("ret"):
            break
    return tuple(seq)


def callees_agree(sib_entry, our_entry, depth=3):
    """Every direct callee pair, in order, has an identical full body (masked), recursively to `depth`
    levels. Wrappers that differ only in which function they forward to share a shape; this is what
    tells them apart, including thunk chains (wrapper -> thunk -> body)."""
    sc, oc = callees(sib_insns, sib_order, sib_entry), callees(our_insns, our_order, our_entry)
    if len(sc) != len(oc):
        return False
    for s, o in zip(sc, oc):
        if s == sib_entry and o == our_entry:  # a loop back to its own entry
            continue
        fs, fo = full(sib_insns, sib_order, s), full(our_insns, our_order, o)
        if fs is None or fo is None or fs != fo:
            return False
        if depth > 1 and not callees_agree(s, o, depth - 1):
            return False
    return True


def drift_score(sib_entry, our_entry):
    """Worst similarity over the direct-callee pairs (difflib ratio of masked full bodies), or None when
    the callee counts differ. Struct offsets are small immediates, so they survive masking: an XDK
    version that grew a field shows up as a few changed operands in an otherwise identical body."""
    import difflib
    sc, oc = callees(sib_insns, sib_order, sib_entry), callees(our_insns, our_order, our_entry)
    if not sc or len(sc) != len(oc):
        return None
    worst = 1.0
    for s, o in zip(sc, oc):
        fs, fo = full(sib_insns, sib_order, s), full(our_insns, our_order, o)
        if fs is None or fo is None:
            return None
        worst = min(worst, difflib.SequenceMatcher(None, fs, fo).ratio())
    return worst


DRIFT_ACCEPT, DRIFT_RUNNER_UP = 0.9, 0.6

def proven_depth(sib_entry, our_entry):
    """How many call levels below the entry are byte-identical (after masking), 0..3."""
    d = 0
    while d < 3 and callees_agree(sib_entry, our_entry, d + 1):
        d += 1
    return d


# Per name: keep the candidates proven deepest (>= 1 level). Deeper XDK code drifts between versions,
# so a shallower proof is not counter-evidence, only weaker evidence.
results = []
for a in sorted(names):
    sh = shape(sib_insns, sib_order, a)
    cands = by_shape.get(sh, []) if sh else []
    depths = {h: proven_depth(a, h) for h in cands}
    best = max(depths.values(), default=0)
    hits = [h for h, d in depths.items() if d == best] if best else []
    for n in names[a]:
        results.append((n, a, sh, cands, hits, best))


def recount(results):
    owners = {}
    for n, _, _, _, hits, d in results:
        if len(hits) == 1:
            owners.setdefault(hits[0], []).append((n, d))
    return owners


def sole_owner(owners):
    """The name owning an address: the only claimant, or the one proven strictly deeper than the rest."""
    ranked = sorted(owners, key=lambda x: -x[1])
    if len(ranked) == 1 or ranked[0][1] > ranked[1][1]:
        return ranked[0][0]
    return None


# An address with a sole owner cannot also be another name: drop it from every other name's hit list
# and repeat until nothing changes (each resolution can unlock another).
while True:
    claimed = recount(results)
    owned = {h: sole_owner(o) for h, o in claimed.items()}
    owned = {h: n for h, n in owned.items() if n}
    changed = False
    for i, (n, a, sh, cands, hits, d) in enumerate(results):
        rest = [h for h in hits if owned.get(h, n) == n]
        if rest != hits and (rest or len(hits) == 1):
            results[i] = (n, a, sh, cands, rest, d)
            changed = True
    if not changed:
        break
claimed = recount(results)

# Second pass, only for names with shape candidates but no exact-callee hit: accept one candidate whose
# callees are >= DRIFT_ACCEPT similar when every other candidate is <= DRIFT_RUNNER_UP, and no exact
# match already owns that address.
drift = {}
for n, a, sh, cands, hits, _ in results:
    if hits or not cands:
        continue
    scored = sorted(((drift_score(a, h) or 0.0, h) for h in cands if h not in claimed), reverse=True)
    if scored and scored[0][0] >= DRIFT_ACCEPT and (len(scored) == 1 or scored[1][0] <= DRIFT_RUNNER_UP):
        drift[n] = (scored[0][1], scored[0][0], scored[1][0] if len(scored) > 1 else None)
drift_owners = {}
for n, (h, _, _) in drift.items():
    drift_owners.setdefault(h, []).append(n)

for n, a, sh, cands, hits, d in results:
    if len(hits) == 1 and sole_owner(claimed[hits[0]]) == n:
        print(f"MATCH {n} = {hits[0]:#X}  # sibling {a:#X}, {len(sh)} instructions and callees {d} level(s) deep identical after address masking")
    elif len(hits) == 1:
        others = ", ".join(f"{x} (depth {xd})" for x, xd in claimed[hits[0]] if x != n)
        print(f"SKIP  {n}: {hits[0]:#X} (depth {d}) also fits {others} (sibling {a:#X})")
    elif n in drift and len(drift_owners[drift[n][0]]) == 1:
        h, best, second = drift[n]
        runner = f", next candidate {second:.2f}" if second is not None else ", only candidate"
        print(f"DRIFT {n} = {h:#X}  # sibling {a:#X}, {len(sh)} instructions identical, callees {best:.2f} similar{runner}")
    else:
        print(f"SKIP  {n}: {len(hits)} candidates (sibling {a:#X}, {len(sh) if sh else 0} insns)")
