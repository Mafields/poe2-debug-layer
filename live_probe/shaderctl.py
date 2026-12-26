#!/usr/bin/env python3
"""Turn shaders off and on while the game runs, by editing the probe's control file.

  shaderctl.py list [GROUP]     shaders used in the last second (vertex/compute hash, fragment hash, group, drawn, skipped)
  shaderctl.py hide NAME...     skip these hashes or groups (added to what is already hidden)
  shaderctl.py show NAME...     draw them again
  shaderctl.py alt 1-4 | off    use the replacement vertex shaders <hash>.<n>.spv
  shaderctl.py barrier on | off full GPU barriers before render passes and after dispatches
  shaderctl.py simd 16|32|off   subgroup size for the compute shaders in simd.list
  shaderctl.py snap NAME        save the logger's buffer to <control file>.NAME.trace (use while "alt 4" is on)
  shaderctl.py status           what is switched now
  shaderctl.py reset            back to normal

The control file is $POE2PROBE_CTL, or the Flatpak Steam default. Set it to the same path as in the launch options."""
import os, re, sys, time
CTL = os.environ.get('POE2PROBE_CTL') or os.path.expanduser('~/.var/app/com.valvesoftware.Steam/.local/share/poe2probe.ctl')
GROUPS = ('trails', 'particles', 'pgroup', 'cpufx', 'skinned', 'compute')
def words():
    try: return open(CTL).read().split()
    except FileNotFoundError: return []
def save(w):
    with open(CTL + '.new', 'w') as f: f.write(' '.join(w))
    os.replace(CTL + '.new', CTL); print('now:', ' '.join(w) or 'normal, nothing switched')
def without(w, prefix): return [x for x in w if not x.startswith(prefix)]
def main(a):
    cmd, args = (a[0], a[1:]) if a else ('', []); w = words(); bad = lambda: sys.exit(__doc__)
    if cmd == 'list':
        f = CTL + '.drawn'
        if not os.path.exists(f): sys.exit('no list yet: is the game running with the probe and POE2PROBE_CTL=%s ?' % CTL)
        if time.time() - os.path.getmtime(f) > 5: print('warning: list is old, the game may be closed', file=sys.stderr)
        rows = {}
        for l in open(f):
            v, fr, g, d, s = l.split(); k = rows.setdefault((g, v, fr), [0, 0]); k[0] += int(d); k[1] += int(s)
        for (g, v, fr), (d, s) in sorted(rows.items(), key=lambda x: (x[0][0], -sum(x[1]))):
            if not args or g == args[0]: print(v, fr, '%-9s' % g, 'drawn', d, 'skipped', s)
    elif cmd in ('hide', 'show') and args:
        for x in args:
            if x not in GROUPS and not re.fullmatch('[0-9a-f]{16}', x): sys.exit('%s is not a 16-digit hash or one of: %s' % (x, ', '.join(GROUPS)))
        save([x for x in w if x not in args] + (list(dict.fromkeys(args)) if cmd == 'hide' else []))
    elif cmd == 'alt' and args and args[0] in ('1', '2', '3', '4', 'off'): save(without(w, 'alt') + ([] if args[0] == 'off' else ['alt' + args[0]]))
    elif cmd == 'barrier' and args and args[0] in ('on', 'off'): save(without(w, 'barrier') + (['barrier'] if args[0] == 'on' else []))
    elif cmd == 'simd' and args and args[0] in ('16', '32', 'off'): save(without(w, 'simd') + ([] if args[0] == 'off' else ['simd' + args[0]]))
    elif cmd == 'snap' and args and re.fullmatch('[A-Za-z0-9_]{1,31}', args[0]):
        w = without(w, 'snap'); out = '%s.%s.trace' % (CTL, args[0])
        if 'alt4' not in w: sys.exit('turn the logger on first: shaderctl.py alt 4')
        old = os.stat(out).st_mtime_ns if os.path.exists(out) else 0; save(w + ['snap' + args[0]])
        for _ in range(50):
            time.sleep(0.1)
            if os.path.exists(out) and os.stat(out).st_mtime_ns != old: time.sleep(0.5); print('saved', out); break
        else: print('nothing saved: is the game running?')
        save(w)
    elif cmd == 'status': print(CTL, '\n' + (' '.join(w) or 'normal, nothing switched'))
    elif cmd == 'reset': save([])
    else: bad()
if __name__ == '__main__': main(sys.argv[1:])
