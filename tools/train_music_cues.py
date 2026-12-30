"""Train a small, causal guitar and vocal activity estimator with NumPy and SciPy.

See docs/visual-socket.md for the training archives and attribution. Run with
OPENBLAS_NUM_THREADS=3 python3 tools/train_music_cues.py build/cue-data
"""
import io
import sys
from pathlib import Path
from zipfile import ZipFile

import numpy as np
from scipy import signal
from scipy.io import wavfile
from scipy.special import expit

root = Path(sys.argv[1])
bins = np.rint(np.geomspace(40, 1064, 161) - 40).astype(int)
window = np.hanning(4096).astype('f')
rng = np.random.default_rng(3902)


def frames(wave):
    slices = np.lib.stride_tricks.sliding_window_view(wave, 4096)[::960]
    power = abs(np.fft.rfft(slices * window)) ** 2
    return np.add.reduceat(power[:, :1024], bins[:-1], axis=1).astype('f')


def patches(wave):
    x = frames(wave)
    # Three short looks at the same sound, 40 ms apart.
    stack = np.stack((x[:-4], x[2:-2], x[4:]), axis=1)
    energy = stack.sum(2).mean(1)
    keep = energy > max(1.e-10, energy.max() * .002)
    return stack[keep] / energy[keep, None, None]


def recordings(category):
    path = root / (category + '.npz')
    if path.exists():
        return list(np.load(path).values())
    groups = [[], []]
    with ZipFile(root / (category + '.zip')) as z:
        for name in sorted(z.namelist()):
            if not name.endswith('.wav') or name.startswith('__'): continue
            if category == 'vocals':
                if not name.startswith('FULL/') or any(x in name for x in
                        ('inhaled', 'vocal_fry', 'trill', 'lip_trill', 'spoken')): continue
                test = name.split('/')[1] in ('female1', 'male4')
            else:
                test = name.startswith('05_')
            rate, data = wavfile.read(io.BytesIO(z.read(name)))
            if data.ndim == 2: data = data.mean(1)
            if len(data) < rate * .25: continue
            data = signal.resample_poly(data[:rate * 12].astype('f'), 48000, rate)
            wave = data / max(abs(data).max(), .001)
            groups[test].append(patches(wave)[::4])
            if category == 'guitar':
                groups[test].append(patches(np.tanh(7 * wave))[::5])
    result = [np.concatenate(group) for group in groups]
    np.savez(path, *result)
    return result


def backgrounds():
    # Drums, bass, pads, piano-like chords, vibrato and pure test tones.
    groups = []
    t = np.arange(24000, dtype='f') / 48000
    for _ in range(800):
        f = 2 ** rng.uniform(5, 10)
        p = t * f * 2 * np.pi
        chord = 0
        for ratio in [1, 1.26, 1.5][:rng.integers(1, 4)]:
            for k in range(1, rng.integers(2, 10)):
                a = np.exp(-t * rng.uniform(.2, 6) * k**.45) / k**1.3
                chord += a * np.sin(p * ratio * k + rng.uniform(0, 6))
        drum = rng.normal(size=len(t)).astype('f') * np.exp(-t*rng.uniform(4, 40))
        kick = np.sin(2*np.pi*(rng.uniform(38, 100)*t-2*np.exp(-t*55))) * np.exp(-10*t)
        for x in (chord, drum, kick, np.sin(p)):
            groups.append(patches(np.ascontiguousarray(x, dtype='f'))[::2])
    return np.concatenate(groups)


def batch(n, split):
    x = np.zeros((n, 3, 160), dtype='f')
    scores = []
    for sounds, fraction in ((guitar[split], .48), (vocals[split], .48), (noise, .72), (noise, .36)):
        a = sounds[rng.integers(len(sounds), size=n)]
        gain = 10 ** rng.uniform(-.8, .6, (n, 1, 1)) * (rng.random((n, 1, 1)) < fraction)
        source = a * gain
        scores.append(source[:, -1].sum(1))
        x += source
    # Vary timbre and EQ in every mixture.
    x *= np.exp(rng.normal(0, .45, (n, 1, 160)) +
                rng.uniform(-1.3, 1.3, (n, 1, 1)) * np.linspace(-1, 1, 160))
    total = np.maximum(1.e-8, np.sum(scores, axis=0))
    target = np.sqrt(np.array(scores[:2]).T / total[:, None])
    db = np.log1p(1.e6*x/np.maximum(1.e-8, x.sum(2).mean(1)[:,None,None]))
    features = np.concatenate((db[:,2], db[:,2]-db[:,1], db[:,1]-db[:,0]), 1)
    return features, np.hstack((np.clip((target-.12)*4, 0, 1), target)).astype('f')


guitar = recordings('guitar')
vocals = recordings('vocals')
noise = backgrounds()
print('Examples', [x.shape for x in guitar + vocals + [noise]], flush=True)
val, expected = batch(5000, 1)
# Fit normalization from training examples only.
train, _ = batch(10000, 0)
mean, scale = train.mean(0), 1 / (train.std(0)+.01)
W = [rng.normal(0, (2/a)**.5, (a,b)).astype('f') for a,b in [(480,128),(128,64),(64,4)]]
B = [np.zeros(w.shape[1], dtype='f') for w in W]
m = [np.zeros_like(p) for p in W+B]
v = [np.zeros_like(p) for p in W+B]


def predict(x):
    x = (x-mean)*scale
    layer1 = np.maximum(x @ W[0]+B[0], 0)
    layer2 = np.maximum(layer1 @ W[1]+B[1], 0)
    return x, layer1, layer2, expit(layer2 @ W[2]+B[2])


for step in range(5001):
    x, y = batch(384, 0)
    x, a, b, out = predict(x)
    dz = (out-y) / len(x)
    db = (dz @ W[2].T) * (b>0)
    da = (db @ W[1].T) * (a>0)
    for i, (p, g) in enumerate(zip(W+B, [x.T@da, a.T@db, b.T@dz, da.sum(0), db.sum(0), dz.sum(0)])):
        m[i] = .9*m[i]+.1*g
        v[i] = .999*v[i]+.001*g*g
        p -= (.001 if step<4000 else .00025) * m[i]/(np.sqrt(v[i])+1.e-7)
    if step % 500 == 0:
        val_out = predict(val)[-1]
        hyp = val_out[:,:2]>.65
        label = expected[:,:2]>.5
        tp = (hyp & label).sum(0)
        print(step, 'precision', tp/hyp.sum(0), 'recall', tp/label.sum(0), flush=True)
        with open(root/'music_cues.f32','wb') as output:
            for p in [mean, scale, *W, *B]:
                p.astype('<f4').tofile(output)
