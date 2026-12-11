import os, sys, json, re, struct, numpy as np
root = sys.argv[1]
names = ['C','C#','D','D#','E','F','F#','G','G#','A','A#','B']
def read(p):
    b = open(p,'rb').read()
    i = 12
    while i < len(b):
        cid = b[i:i+4]; sz = struct.unpack('<I', b[i+4:i+8])[0]
        if cid == b'data':
            a = np.frombuffer(b[i+8:i+8+sz], dtype='<i2').astype(np.float32)/32768
            return a.reshape(-1,2)
        i += 8 + sz + (sz&1)
def f0(x, sr, fmin, fmax):
    # YIN-like normalised difference on mono segment
    n = len(x); W = n//2
    maxlag = min(int(sr/fmin)+2, W)
    minlag = int(sr/fmax)
    X = np.fft.rfft(x, 2*n); ac = np.fft.irfft(X*np.conj(X))[:maxlag+1]
    cs = np.concatenate([[0], np.cumsum(x*x)])
    e0 = cs[W]
    d = np.array([cs[W]-cs[0] + cs[W+t]-cs[t] - 2*np.dot(x[:W], x[t:t+W]) for t in range(maxlag+1)])
    cm = d.copy(); cm[0]=1; cm[1:] = d[1:]*np.arange(1,maxlag+1)/np.maximum(np.cumsum(d[1:]),1e-12)
    rng = cm[minlag:maxlag]
    idx = None
    below = np.where(rng < 0.15)[0]
    if len(below):
        k = below[0]
        while k+1 < len(rng) and rng[k+1] < rng[k]: k += 1
        idx = k
    else:
        idx = int(np.argmin(rng))
    t = idx + minlag
    if 1 <= t < maxlag:
        a,b_,c = cm[t-1],cm[t],cm[t+1]; den = a-2*b_+c
        t = t + (0.5*(a-c)/den if den != 0 else 0)
    return sr/t, float(cm[int(round(t))]) if int(round(t)) <= maxlag else 1.0
res = []
for dp, dn, fn in os.walk(root):
    for f in sorted(fn):
        if f.startswith('._') or not f.endswith('.wav'): continue
        m = re.match(r'^(.*)_([A-G]#?)(-?\d)_(\d+)\.wav$', f)
        note = names.index(m.group(2)) + 12*int(m.group(3))
        a = read(os.path.join(dp,f)); sr = 48000
        mono = a.mean(1); env = np.abs(a).max(1)
        pk = float(env.max())
        thr = pk*10**(-50/20)
        on = int(np.argmax(env > max(thr, 10**(-80/20))))
        on60 = int(np.argmax(env > 10**(-60/20)))
        # tail: last sample above -60 dBFS
        last = len(env) - int(np.argmax(env[::-1] > 10**(-60/20)))
        endlvl = 20*np.log10(np.sqrt(np.mean(mono[-2400:]**2))+1e-12)
        hz_exp = 440*2**((note-69)/12)   # smpl unity as MIDI
        seg = mono[on+int(0.08*sr): on+int(0.08*sr)+ int(max(0.12, 8/hz_exp)*sr)]
        if len(seg) < 2048: seg = mono[on:on+8192]
        hz, conf = f0(seg.astype(np.float64), sr, hz_exp/2.3, min(hz_exp*2.3, 8000))
        cents = 1200*np.log2(hz/hz_exp)
        corr = (np.corrcoef(a[:,0], a[:,1])[0,1]) if a[:,0].std()>0 and a[:,1].std()>0 else 1
        res.append(dict(path=os.path.relpath(os.path.join(dp,f), root), note=note, peak_db=20*np.log10(pk+1e-12),
            onset_ms=on/sr*1000, onset60_ms=on60/sr*1000, last_ms=last/sr*1000, len_ms=len(env)/sr*1000,
            end_db=float(endlvl), hz=float(hz), cents=float(cents), conf=float(conf), lr_corr=float(corr)))
json.dump(res, open('analysis.json','w'), indent=0)
print(len(res))
