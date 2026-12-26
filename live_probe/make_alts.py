"""Build variants of the two Shroud ribbon vertex shaders. <hash>.<n>.spv:
1 clamp neighbour index to the ribbon's own count; 2 cull segments longer than 400 units;
3 cull if the next slot is dead or belongs to another emitter; 4 trace inputs/outputs to the probe's buffer.
Input: <hash>.spvasm made with "spirv-dis --no-color" from your own shader dump. The edits use the IDs of
those exact two shaders, so a game update that changes them needs new edits."""
import re, subprocess, sys
if len(sys.argv) != 4: sys.exit('usage: make_alts.py SPIRV_AS DIR_WITH_SPVASM OUT_DIR')
AS, SRC, OUT = sys.argv[1:4]
def one(s, a, b):
    assert s.count(a) == 1, (s.count(a), a); return s.replace(a, b)
def after(s, id, new):
    m = re.search(r'^ *%%%s = .*\n' % id, s, re.M); assert m, id
    return s[:m.end()] + new + s[m.end():]
def cull(s, cond):
    m = re.search(r'^( *)%1084 = OpSelect %bool %1083 %409 %true\n', s, re.M); assert m
    return s[:m.start()] + '%x_old = OpSelect %bool %1083 %409 %true\n' + cond + '%1084 = OpLogicalOr %bool %x_old %x_cond\n' + s[m.end():]
def types(s, t):
    i = s.index('%main = OpFunction'); return s[:i] + t + s[i:]
for h in ('86f48c21e6b9f05e', 'db9d4ae1f7729dc1'):
    src = open('%s/%s.spvasm' % (SRC, h)).read(); v = {}
    a = after(src, 419, '%x_last = OpISub %uint %419 %uint_1\n')
    for r, i in ((441, 437), (476, 472), (522, 518)):
        # last valid neighbour offset; slots past the end are culled anyway
        a = re.sub(r'%%%d = OpISub %%uint %%uint_31 %%%d\n' % (r, i), '%%x_m%d = OpExtInst %%uint %%1 UMax %%x_last %%%d\n%%%d = OpISub %%uint %%x_m%d %%%d\n' % (r, i, r, r, i), a)
    assert a.count('UMax %x_last') == 3; v[1] = a
    v[2] = cull(types(src, '%x_big = OpConstant %float 400\n'), '%x_cond = OpFOrdGreaterThan %bool %554 %x_big\n')
    nxt = '%x_pp = OpAccessChain %_ptr_Uniform_float %particles_data_read %int_0 %495 %int_4\n%x_ph = OpLoad %float %x_pp\n'
    v[3] = cull(src, nxt + '%x_up = OpAccessChain %_ptr_Uniform_uint %particles_data_read %int_0 %495 %int_2\n%x_uid = OpLoad %uint %x_up\n'
        '%x_c1 = OpFOrdLessThan %bool %x_ph %float_0\n%x_c2 = OpINotEqual %bool %x_uid %288\n%x_cond = OpLogicalOr %bool %x_c1 %x_c2\n')
    t = one(src, 'OpMemoryModel Logical GLSL450', 'OpMemoryModel PhysicalStorageBuffer64 GLSL450')
    t = one(t, 'OpCapability SampledBuffer\n', 'OpCapability SampledBuffer\nOpCapability PhysicalStorageBufferAddresses\nOpExtension "SPV_KHR_physical_storage_buffer"\n')
    t = one(t, '               OpDecorate %scene_infos DescriptorSet 1\n', 'OpDecorate %x_arr ArrayStride 4\nOpMemberDecorate %x_buf 0 Offset 0\nOpMemberDecorate %x_buf 1 Offset 64\nOpDecorate %x_buf Block\nOpDecorate %scene_infos DescriptorSet 1\n')
    t = types(t, '''%x_lo = OpConstant %uint 2702107905
%x_hi = OpConstant %uint 2702107906
%x_addr = OpConstantComposite %v2uint %x_lo %x_hi
%x_arr = OpTypeRuntimeArray %uint
%x_buf = OpTypeStruct %uint %x_arr
%x_pbuf = OpTypePointer PhysicalStorageBuffer %x_buf
%x_pu = OpTypePointer PhysicalStorageBuffer %uint
%x_mask = OpConstant %uint 262143
''' + ''.join('%%x_k%d = OpConstant %%uint %d\n' % (i, 1000 + i) for i in range(0)))
    vals = []; pre = ''
    def f(x):
        global pre; n = '%%x_b%d' % len(vals); pre += '%s = OpBitcast %%uint %s\n' % (n, x); vals.append(n)
    def vec(x):
        global pre
        for c in range(3): n = '%%x_e%d' % len(vals); pre += '%s = OpCompositeExtract %%float %s %d\n' % (n, x, c); f(n)
    vals += ['%x_seq', '%518', '%519', '%307', '%x_start']
    for x in ('%280', '%550', '%504', '%469'): vec(x)
    f('%282'); vals += ['%288', '%401', '%x_cu']
    for x in ('%290', '%513'): n = '%%x_e%d' % len(vals); pre += '%s = OpCompositeExtract %%float %s 0\n' % (n, x); f(n)
    f('%x_ph'); vec('%629'); vec('%1027'); f('%x_time'); f('%917'); assert len(vals) == 32, len(vals)
    body = nxt + '%x_tp = OpAccessChain %_ptr_Uniform_float %particles_emitter_data %int_0 %210 %int_11\n%x_time = OpLoad %float %x_tp\n' + pre + '''%x_start = OpLoad %uint %211
%x_cu = OpSelect %uint %1084 %uint_1 %uint_0
%x_d1 = OpFOrdEqual %bool %433 %float_0
%x_d2 = OpFOrdEqual %bool %424 %float_0
%x_do = OpLogicalAnd %bool %x_d1 %x_d2
OpSelectionMerge %x_end None
OpBranchConditional %x_do %x_then %x_end
%x_then = OpLabel
%x_b = OpBitcast %x_pbuf %x_addr
%x_cp = OpAccessChain %x_pu %x_b %int_0
%x_seq = OpAtomicIAdd %uint %x_cp %uint_1 %uint_0 %uint_1
%x_rec = OpBitwiseAnd %uint %x_seq %x_mask
%x_base = OpIMul %uint %x_rec %uint_32
'''
    con = ''
    for i, x in enumerate(vals):
        con += '%%x_i%d = OpConstant %%uint %d\n' % (i, i)
        body += '%%x_o%d = OpIAdd %%uint %%x_base %%x_i%d\n%%x_q%d = OpAccessChain %%x_pu %%x_b %%int_1 %%x_o%d\nOpStore %%x_q%d %s Aligned 4\n' % (i, i, i, i, i, x)
    body += 'OpBranch %x_end\n%x_end = OpLabel\n'
    t = types(t, ''); t = t.replace('%main = OpFunction', '@@main = OpFunction', 1)
    # reuse existing uint constants: duplicates of scalar constants are allowed
    t = t.replace('@@main', con + '%main', 1)
    v[4] = after(t, 1084, body)
    for n, s in v.items():
        open('%s/%s.%d.spvasm' % (OUT, h, n), 'w').write(s)
        subprocess.run([AS, '--target-env', 'vulkan1.1', '%s/%s.%d.spvasm' % (OUT, h, n), '-o', '%s/%s.%d.spv' % (OUT, h, n)], check=True)
