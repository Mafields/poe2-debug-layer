"""Load a trace file into a list of dicts, oldest first."""
import struct
F = 'seq slot block count start sx sy sz px py pz nx ny nz qx qy qz phase uid drawuid culled w0 w1 nphase cx cy cz wx wy wz time width'.split()
FL = set('sx sy sz px py pz nx ny nz qx qy qz phase w0 w1 nphase cx cy cz wx wy wz time width'.split())
FMT = '<' + ''.join('f' if k in FL else 'I' for k in F)
def load(p):
    b = open(p, 'rb').read(); n = struct.unpack_from('<I', b)[0]
    r = [dict(zip(F, x)) for x in struct.iter_unpack(FMT, b[64:64 + min(n, 262144) * 128])]
    return n, sorted(r, key=lambda x: x['seq'])
