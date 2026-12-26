"""Print ribbons frame by frame around bad positions (x under half the typical x, so pulled to the origin).
Numbers are x divided by the typical x; * means the segment was not drawn. Usage: frames.py FILE.trace"""
import sys,collections; from read_trace import load
from statistics import median
n,r=load(sys.argv[1]); F=collections.OrderedDict()
for x in r: F.setdefault((x['uid'],x['start'],x['block']),collections.OrderedDict()).setdefault(round(x['time'],4),{})[x['slot']]=x
good=[(x['sx'],x['sy']) for x in r if not x['culled']]; cx,cy=median(a for a,_ in good),median(b for _,b in good); print('typical',cx,cy)
# conflicting values within one frame would mean the buffer changed between draws
vals=collections.defaultdict(set)
for x in r: vals[(x['uid'],x['start'],x['block'],round(x['time'],4),x['slot'])].add((x['sx'],x['sy'],x['sz']))
print('slot values',len(vals),'changing within a frame',sum(len(v)>1 for v in vals.values()))
bad=[k for k,t in F.items() if any(abs(x['sx'])<abs(cx)/2 and not x['culled'] for s in t.values() for x in s.values())]; print('ribbons',len(F),'with bad',len(bad))
allbad=collections.Counter()
for k,t in F.items():
    for tm,s in t.items():
        b=tuple(sorted(i for i,x in s.items() if abs(x['sx'])<abs(cx)/2 and not x['culled']))
        allbad[len(b)]+=1
print('bad slots per ribbon-frame',sorted(allbad.items()))
for k in bad[:3]:
    print('\nribbon uid',k[0],'start',k[1],'block',k[2]); ts=list(F[k]); first=next(i for i,tm in enumerate(ts) if any(abs(x['sx'])<abs(cx)/2 and not x['culled'] for x in F[k][tm].values()))
    for tm in ts[max(0,first-2):first+4]:
        s=F[k][tm]; print(' t=%.4f phase %.3f'%(tm,next(iter(s.values()))['phase']),'slots',min(s),'-',max(s)); print('   ',' '.join('%d%s:%.4f'%(i,'*' if s[i]['culled'] else '',s[i]['sx']/cx) for i in sorted(s)))
