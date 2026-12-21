"""
Scores the beat detector against reference annotations.

    python3 score_beats.py <path to TVANDBeatTest> song.wav song.beats [song2.wav song2.beats ...]

A .beats file has one beat per line: "seconds position-in-bar" (1 = bar
line), the layout used by the GTZAN and Ballroom annotations. Prints the
beat and bar-line F-measures at a 70 ms tolerance.
"""
import sys, subprocess
exe = sys.argv[1]
pairs = sys.argv[2:]
for i in range(0, len(pairs), 2):
    wav, ann = pairs[i], pairs[i+1]
    ref = [(float(l.split()[0]), int(l.split()[1])) for l in open(ann) if l.strip() and not l.startswith('#')]
    out = subprocess.run([exe, wav], capture_output=True, text=True).stdout
    est = [(float(l.split()[1]), int(l.split()[2])) for l in out.splitlines() if l.startswith('BEAT ')]
    head = [l for l in out.splitlines() if l.startswith(wav)][0]
    def f1(r, e, tol=0.07):
        hit = sum(1 for t,_ in e if any(abs(t-u) <= tol for u,_ in r))
        p = hit/len(e) if e else 0; rc = hit/len(r) if r else 0
        return 2*p*rc/(p+rc) if p+rc else 0
    rd = [x for x in ref if x[1]==1]; ed = [x for x in est if x[1]==1]
    print(f"{head}\n  beats F1={f1(ref,est):.2f} ({len(est)} est / {len(ref)} ref)  downbeats F1={f1(rd,ed):.2f} ({len(ed)}/{len(rd)})")
    # tempo of reference
    import statistics
    ibi = [b[0]-a[0] for a,b in zip(ref, ref[1:])]
    print(f"  reference tempo {60/statistics.median(ibi):.1f} bpm, first downbeat {rd[0][0] if rd else -1:.3f}, est first downbeat {ed[0][0] if ed else -1:.3f}")
