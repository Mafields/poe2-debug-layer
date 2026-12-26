"""Summarise trace files: distances, ranges, and segments over 400 units. Usage: analyse.py FILE.trace..."""
import sys,collections,math; from read_trace import load
for p in sys.argv[1:]:
    n,r=load(p); live=[x for x in r if not x['culled']]; print('==',p,'records',n,'kept',len(r),'drawn',len(live))
    if not live: continue
    d=lambda x,a,b: math.dist([x[a+c] for c in 'xyz'],[x[b+c] for c in 'xyz'])
    print('count',collections.Counter(x['count'] for x in r).most_common(5),'| ribbons',len({(x['start'],x['block'],x['uid']) for x in live}),'| slots',sorted(collections.Counter(x['slot'] for x in live).items()))
    for a,b in (('p','s'),('s','n'),('n','q'),('s','c'),('c','w')):
        v=sorted(d(x,a,b) for x in live); print(a+b,'median %.1f p90 %.1f p99 %.1f max %.1f'%tuple(v[min(len(v)-1,int(len(v)*q))] for q in(.5,.9,.99,1)))
    for k in('w0','w1','width','phase','nphase','time'):
        v=sorted(x[k] for x in live); print(k,'min %.3f med %.3f max %.3f'%(v[0],v[len(v)//2],v[-1]))
    bad=[x for x in live if d(x,'s','n')>400]; print('BAD',len(bad),'by slot',collections.Counter(x['slot'] for x in bad).most_common(12),'times',len({x['time'] for x in bad}),'of',len({x['time'] for x in live}))
    for x in bad[:14]: print({k:(round(v,3 if 'time' in k or 'phase' in k else 1) if isinstance(v,float) else v) for k,v in x.items() if k not in('cx','cy','cz','wx','wy','wz','culled')})
