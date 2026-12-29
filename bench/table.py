import sys,statistics as s,os
d=sys.argv[1]; T=sys.argv[2:]; R={}
for t in T:
    p=f"{d}/{t}.dat"
    if not os.path.exists(p): continue
    L=[l.split() for l in open(p) if l.strip()]; h=L[0]
    for i,n in enumerate(h):
        v=[float(r[i]) for r in L[1:] if len(r)>i and r[i] not in('_','?','-')]
        R.setdefault(n,{})[t]=(s.median(v),len(v)) if v else None
print("median ms per sample, lower is better (n)"); print(f"{'benchmark':32}"+"".join(f"{t:>18}" for t in T))
for n,r in R.items(): print(f"{n:32}"+"".join(f"{(f'{r[t][0]:.1f} ({r[t][1]})' if r.get(t) else '-'):>18}" for t in T))
