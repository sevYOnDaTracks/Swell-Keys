import os, struct, sys, json, collections
root = sys.argv[1]
out = []
for dp, dn, fn in os.walk(root):
    for f in sorted(fn):
        if f.startswith('._') or not f.lower().endswith('.wav'): continue
        p = os.path.join(dp, f)
        d = {'path': os.path.relpath(p, root), 'size': os.path.getsize(p), 'chunks': []}
        with open(p, 'rb') as fh:
            h = fh.read(12)
            if h[:4] not in (b'RIFF', b'RF64') or h[8:12] != b'WAVE':
                d['err'] = 'not riff'; out.append(d); continue
            while True:
                ch = fh.read(8)
                if len(ch) < 8: break
                cid, sz = ch[:4].decode('latin1'), struct.unpack('<I', ch[4:])[0]
                d['chunks'].append(cid)
                if cid == 'fmt ':
                    b = fh.read(sz)
                    fmt, nch, sr, br, ba, bits = struct.unpack('<HHIIHH', b[:16])
                    d.update(fmt=fmt, ch=nch, sr=sr, bits=bits)
                    if sz & 1: fh.read(1)
                    continue
                if cid == 'data':
                    d['dataBytes'] = sz
                if cid == 'smpl':
                    b = fh.read(sz)
                    vals = struct.unpack('<9I', b[:36])
                    d['smpl_unity'] = vals[3]; d['smpl_loops'] = vals[7]
                    if vals[7]:
                        d['loop'] = struct.unpack('<6I', b[36:60])
                    if sz & 1: fh.read(1)
                    continue
                if cid in ('inst','LIST','acid','cue '):
                    b = fh.read(sz)
                    if cid == 'inst': d['inst'] = list(b[:7])
                    if cid == 'LIST': d['list'] = b[:80].decode('latin1', 'replace')
                    if sz & 1: fh.read(1)
                    continue
                fh.seek(sz + (sz & 1), 1)
        if 'dataBytes' in d and 'bits' in d:
            d['secs'] = d['dataBytes'] / (d['ch'] * d['bits'] // 8) / d['sr']
        out.append(d)
json.dump(out, open('headers.json', 'w'))
c = collections.Counter((x.get('fmt'), x.get('ch'), x.get('sr'), x.get('bits')) for x in out)
print('format counts (fmt,ch,sr,bits):', c)
print('chunk sets:', collections.Counter(tuple(x['chunks']) for x in out).most_common(8))
print('with smpl loops:', sum(1 for x in out if x.get('smpl_loops')), ' with smpl:', sum(1 for x in out if 'smpl_unity' in x))
print('errors:', [x for x in out if 'err' in x][:5])
secs = [x['secs'] for x in out if 'secs' in x]
print('secs min/max/mean', min(secs), max(secs), sum(secs)/len(secs))
names = collections.Counter()
import re
for x in out:
    b = os.path.basename(x['path'])
    m = re.match(r'^(.*)_([A-G]#?)(-?\d)_(\d+)\.wav$', b)
    names['match' if m else 'nomatch:' + b] += 1
print(names.most_common(10))
per = collections.defaultdict(list)
for x in out: per[os.path.dirname(x['path'])].append(x)
for k, v in sorted(per.items()):
    s = [y['secs'] for y in v]; vel = collections.Counter(os.path.basename(y['path']).rsplit('_',1)[1] for y in v)
    print(f"{k:32s} n={len(v)} sr={set(y['sr'] for y in v)} bits={set(y['bits'] for y in v)} ch={set(y['ch'] for y in v)} secs={min(s):.2f}-{max(s):.2f} vel={dict(vel)} smpl={sum(1 for y in v if 'smpl_unity' in y)} list={v[0].get('list','')[:40]!r}")
