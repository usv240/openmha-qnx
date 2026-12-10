#!/usr/bin/env python3
"""train.py - train hearing-scene's acoustic-scene classifier and write it out as a C header.

    python scene/train.py VOICES_DIR SCENE_FEAT_EXE [OUTDIR]

VOICES_DIR holds 48 kHz mono speech WAVs (scene/make-voices.ps1 makes them with Windows text-to-speech,
named <voice>-rate<r>.wav). SCENE_FEAT_EXE is scene-feat.c built for the host: features are computed by
the same C code hearing-scene runs on QNX, so training and the target see identical numbers.

Four scenes, one per hearing program in target/hearing:
  quiet     a quiet room, sometimes with soft or distant speech, or     -> program quiet
            a silent or muted microphone
  everyday  conversation-level speech over mild background noise      -> program everyday
  noisy     loud noise: babble, traffic rumble, cafeteria, wideband   -> program noisy
            (sometimes with a talker in it at poor signal-to-noise)
  music     synthesized music: chords, melody, bass, sometimes drums  -> program music

Everything is synthetic: speech from text-to-speech voices, noise and music generated here. One voice is
held out completely (its speech appears in no training clip, not even as babble), and the accuracy
reported is on clips built from it with fresh noise and music. This demonstrates the architecture: it is
not a validated classifier, and it has never heard a real room.

Writes OUTDIR/scene_model.h (the weights, the feature scaling and the class names) and OUTDIR/report.txt.

SPDX-License-Identifier: AGPL-3.0-or-later
"""
import glob
import os
import subprocess
import sys
import tempfile

import numpy as np
import scipy.io.wavfile as wavfile

RATE = 48000
CLIP_S = 6.0
CLASSES = ["quiet", "everyday", "noisy", "music"]
NFEAT = 12
HIDDEN = 16
FEATURES = ["level", "level_sd", "level_range", "level_change", "tilt_low_high", "tilt_mid_high",
            "tilt_sd", "zcr", "zcr_sd", "pauses", "level_smoothness", "peak_over_mean"]


def db(x):
    return 10 ** (x / 20)


def rms(x):
    return np.sqrt(np.mean(x ** 2) + 1e-20)


def set_level(x, level_db, voiced=False):
    ref = x[np.abs(x) > 0.02 * np.abs(x).max()] if voiced else x
    return x * db(level_db) / rms(ref)


def coloured(rng, n, slope):
    """Noise with power falling as f^-slope (0 white, 1 pink, 2 brown)."""
    s = np.fft.rfft(rng.standard_normal(n))
    f = np.fft.rfftfreq(n, 1 / RATE)
    f[0] = f[1]
    s *= f ** (-slope / 2)
    s[f < 20] = 0
    return np.fft.irfft(s, n)


def one_pole(x, fc, high=False):
    a = 1 - np.exp(-2 * np.pi * fc / RATE)
    from scipy.signal import lfilter
    lo = lfilter([a], [1, a - 1], x)
    return x - lo if high else lo


class Voices:
    def __init__(self, files):
        self.clips = []
        for f in files:
            r, x = wavfile.read(f)
            assert r == RATE, f
            x = x.astype(np.float64) / 32768
            on = np.flatnonzero(np.abs(x) > 1e-3)
            self.clips.append(x[on[0]:on[-1]])

    def speech(self, rng, n, pauses=True):
        """n samples of one talker; sometimes with a pause, as a conversation has."""
        x = self.clips[rng.integers(len(self.clips))]
        start = rng.integers(0, len(x) - n)
        y = x[start:start + n].copy()
        if pauses and rng.random() < 0.6:
            for _ in range(rng.integers(1, 3)):
                g = int(rng.uniform(0.3, 1.4) * RATE)
                p = rng.integers(0, n - g)
                y[p:p + g] = 0
        return y

    def babble(self, rng, n, talkers):
        y = np.zeros(n)
        for _ in range(talkers):
            y += set_level(self.speech(rng, n, pauses=False), rng.uniform(-6, 0), voiced=True)
        return y


def room_noise(rng, n):
    x = coloured(rng, n, rng.uniform(1.0, 2.0))
    if rng.random() < 0.4:  # ventilation or fridge hum
        f0 = rng.choice([50, 60, 100, 120]) * rng.uniform(0.98, 1.02)
        t = np.arange(n) / RATE
        x = x / rms(x) + rng.uniform(0.2, 1.0) * np.sin(2 * np.pi * f0 * t)
    return x


def clinks(rng, n):
    y = np.zeros(n)
    t = np.arange(int(0.15 * RATE)) / RATE
    for _ in range(rng.integers(3, 12)):
        p = rng.integers(0, n - len(t))
        f = rng.uniform(2000, 6000)
        y[p:p + len(t)] += rng.uniform(0.3, 1) * np.sin(2 * np.pi * f * t) * np.exp(-t * rng.uniform(25, 60))
    return y


def loud_noise(rng, n, voices):
    kind = rng.integers(5)
    if kind == 0:  # babble: a crowd
        x = voices.babble(rng, n, rng.integers(5, 12))
    elif kind == 1:  # traffic or engine: rumble that swells and fades
        t = np.arange(n) / RATE
        x = coloured(rng, n, rng.uniform(1.5, 2.2))
        x *= 1 + rng.uniform(0.2, 0.7) * np.sin(2 * np.pi * rng.uniform(0.05, 0.4) * t + rng.uniform(0, 6))
    elif kind == 2:  # cafeteria: babble, clatter and room noise
        x = voices.babble(rng, n, rng.integers(4, 9))
        x = x / rms(x) + rng.uniform(0.2, 0.8) * clinks(rng, n) / (rms(clinks(rng, n)) + 1e-9)
    elif kind == 3:  # wideband: wind, rain, a fan up close
        x = coloured(rng, n, rng.uniform(0.0, 1.2))
    else:  # a few talkers close by
        x = voices.babble(rng, n, rng.integers(2, 5))
    return x


def music(rng, n):
    """Synthetic music: chords and a melody of harmonic notes, a bass line, sometimes drums."""
    t = np.arange(n) / RATE
    y = np.zeros(n)
    bpm = rng.uniform(60, 160)
    beat = 60 / bpm
    root = rng.uniform(110, 260)
    scale = np.array([0, 2, 4, 5, 7, 9, 11, 12, 14, 16])
    bright = rng.uniform(0.6, 1.6)  # how fast the harmonics fall off
    sustain = rng.random() < 0.4    # strings or organ: slow attack, long notes

    def note(f, start, dur, amp):
        i0, i1 = int(start * RATE), min(n, int((start + dur) * RATE))
        if i0 >= n or i1 <= i0:
            return
        tt = t[:i1 - i0]
        att = 0.15 if sustain else 0.005
        env = np.minimum(1, tt / att) * (np.exp(-tt * (0.5 if sustain else rng.uniform(2, 6))))
        vib = 1 + (0.004 * np.sin(2 * np.pi * 5.5 * tt) if sustain else 0)
        s = np.zeros_like(tt)
        for k in range(1, 9):
            if f * k > 12000:
                break
            s += np.sin(2 * np.pi * f * k * tt * vib) / k ** bright
        y[i0:i1] += amp * env * s

    pos = rng.uniform(0, beat)
    chord_len = beat * rng.choice([2, 4])
    while pos < CLIP_S:  # chords
        deg = rng.choice([0, 3, 4, 5])
        for d in (0, 2, 4):
            note(root * 2 ** (scale[(deg + d) % 7] / 12), pos, chord_len * 1.1, 0.25)
        note(root / 2 * 2 ** (scale[deg] / 12), pos, chord_len, 0.4)  # bass
        pos += chord_len
    pos = 0.0
    while pos < CLIP_S:  # melody
        dur = beat * rng.choice([0.5, 1, 1, 2])
        if rng.random() < 0.85:
            note(2 * root * 2 ** (rng.choice(scale) / 12), pos, dur, 0.35)
        pos += dur
    if rng.random() < 0.6:  # drums
        kick = np.sin(2 * np.pi * np.cumsum(np.linspace(120, 45, int(0.2 * RATE))) / RATE)
        kick *= np.exp(-np.arange(len(kick)) / RATE * 18)
        snare = rng.standard_normal(int(0.15 * RATE)) * np.exp(-np.arange(int(0.15 * RATE)) / RATE * 30)
        hat = one_pole(rng.standard_normal(int(0.05 * RATE)), 6000, high=True) * np.exp(
            -np.arange(int(0.05 * RATE)) / RATE * 80)
        pos, k = 0.0, 0
        while pos < CLIP_S - 0.25:
            i = int(pos * RATE)
            hit = kick if k % 2 == 0 else snare * 0.5
            y[i:i + len(hit)] += 0.8 * hit[:n - i]
            j = int((pos + beat / 2) * RATE)
            if j < n:
                y[j:j + len(hat)] += 0.3 * hat[:n - j]
            pos += beat
            k += 1
    return y


def scene(rng, cls, voices):
    n = int(CLIP_S * RATE)
    if cls == "quiet":
        r = rng.random()
        if r < 0.1:  # a muted or disconnected microphone: digital silence
            return np.zeros(n, np.float32)
        if r < 0.25:  # the noise floor of the converter alone
            return set_level(coloured(rng, n, rng.uniform(0, 1)), rng.uniform(-120, -80)).astype(np.float32)
        x = set_level(room_noise(rng, n), rng.uniform(-78, -54))
        if rng.random() < 0.5:  # soft or distant speech
            x += set_level(voices.speech(rng, n), rng.uniform(-56, -42), voiced=True)
    elif cls == "everyday":
        lev = rng.uniform(-38, -16)
        x = set_level(voices.speech(rng, n), lev, voiced=True)
        bg = room_noise(rng, n) if rng.random() < 0.6 else voices.babble(rng, n, rng.integers(3, 8))
        x += set_level(bg, lev - rng.uniform(10, 30))
    elif cls == "noisy":
        lev = rng.uniform(-42, -14)
        x = set_level(loud_noise(rng, n, voices), lev)
        if rng.random() < 0.6:  # someone talking in it
            x += set_level(voices.speech(rng, n), lev + rng.uniform(-6, 4), voiced=True)
    else:
        x = set_level(music(rng, n), rng.uniform(-42, -14))
        if rng.random() < 0.3:
            x += set_level(room_noise(rng, n), rms_db(x) - rng.uniform(20, 35))
    if rng.random() < 0.5:  # a duller microphone or a hand over the ear
        x = one_pole(x, rng.uniform(3000, 9000))
    return np.clip(x, -1, 1).astype(np.float32)


def rms_db(x):
    return 20 * np.log10(rms(x))


def features(exe, clips):
    """Run the C feature code over clips; return (clip index, features) per decision."""
    with tempfile.TemporaryFile() as out:
        p = subprocess.Popen([exe], stdin=subprocess.PIPE, stdout=out)
        for c in clips:
            p.stdin.write(np.int32(len(c)).tobytes())
            p.stdin.write(c.astype("<f4").tobytes())
        p.stdin.close()
        if p.wait() != 0:
            sys.exit("scene-feat failed")
        out.seek(0)
        a = np.loadtxt(out, ndmin=2)
    return a[:, 0].astype(int), a[:, 1:]


def build(rng, voices, per_class, exe):
    clips, labels = [], []
    for k, cls in enumerate(CLASSES):
        for _ in range(per_class):
            clips.append(scene(rng, cls, voices))
            labels.append(k)
    idx, f = features(exe, clips)
    return f, np.array(labels)[idx], idx


def train(x, y, rng, epochs=4000, lr=0.01, l2=1e-4):
    n = len(x)
    w1 = rng.standard_normal((HIDDEN, NFEAT)) * np.sqrt(1 / NFEAT)
    b1 = np.zeros(HIDDEN)
    w2 = rng.standard_normal((len(CLASSES), HIDDEN)) * np.sqrt(1 / HIDDEN)
    b2 = np.zeros(len(CLASSES))
    params = [w1, b1, w2, b2]
    m = [np.zeros_like(p) for p in params]
    v = [np.zeros_like(p) for p in params]
    onehot = np.eye(len(CLASSES))[y]
    for step in range(1, epochs + 1):
        h = np.tanh(x @ w1.T + b1)
        z = h @ w2.T + b2
        z -= z.max(axis=1, keepdims=True)
        p = np.exp(z)
        p /= p.sum(axis=1, keepdims=True)
        dz = (p - onehot) / n
        g2 = dz.T @ h + l2 * w2
        gb2 = dz.sum(axis=0)
        dh = (dz @ w2) * (1 - h ** 2)
        g1 = dh.T @ x + l2 * w1
        gb1 = dh.sum(axis=0)
        for i, g in enumerate([g1, gb1, g2, gb2]):
            m[i] = 0.9 * m[i] + 0.1 * g
            v[i] = 0.999 * v[i] + 0.001 * g * g
            params[i] -= lr * (m[i] / (1 - 0.9 ** step)) / (np.sqrt(v[i] / (1 - 0.999 ** step)) + 1e-8)
    return params


def predict(params, x):
    w1, b1, w2, b2 = params
    z = np.tanh(x @ w1.T + b1) @ w2.T + b2
    return z.argmax(axis=1)


def confusion(y, p):
    c = np.zeros((len(CLASSES), len(CLASSES)), int)
    for a, b in zip(y, p):
        c[a, b] += 1
    lines = ["%-9s" % "" + "".join("%9s" % k for k in CLASSES)]
    for i, k in enumerate(CLASSES):
        lines.append("%-9s" % k + "".join("%9d" % c[i, j] for j in range(len(CLASSES))))
    return "\n".join(lines)


def carr(name, a):
    a = np.atleast_2d(a)
    rows = ["{" + ", ".join("%.7gf" % v for v in r) + "}" for r in a]
    if a.shape[0] == 1:
        return "static const float %s[%d] = %s;\n" % (name, a.shape[1], rows[0])
    return "static const float %s[%d][%d] = {\n    %s\n};\n" % (name, a.shape[0], a.shape[1], ",\n    ".join(rows))


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    vdir, exe = sys.argv[1], os.path.abspath(sys.argv[2])
    outdir = sys.argv[3] if len(sys.argv) > 3 else os.path.dirname(os.path.abspath(__file__))
    files = sorted(glob.glob(os.path.join(vdir, "*.wav")))
    names = sorted({os.path.basename(f).split("-")[0] for f in files})
    held = names[-1]
    train_v = Voices([f for f in files if not os.path.basename(f).startswith(held + "-")])
    test_v = Voices([f for f in files if os.path.basename(f).startswith(held + "-")])
    rng = np.random.default_rng(7)
    xtr, ytr, _ = build(rng, train_v, 160, exe)
    xte, yte, cte = build(np.random.default_rng(8), test_v, 50, exe)
    mean, sd = xtr.mean(axis=0), xtr.std(axis=0) + 1e-6
    params = train((xtr - mean) / sd, ytr, np.random.default_rng(9))
    ptr = predict(params, (xtr - mean) / sd)
    pte = predict(params, (xte - mean) / sd)
    # hearing-scene changes program only when one class has led for 3 s; per clip, the majority of its
    # decisions is close to what that does.
    clip_ok = [np.bincount(pte[cte == c], minlength=4).argmax() == yte[cte == c][0] for c in np.unique(cte)]
    report = [
        "scene classifier: %d features -> %d tanh -> %d classes (%s)" % (NFEAT, HIDDEN, len(CLASSES),
                                                                       ", ".join(CLASSES)),
        "voices: trained on %s; tested on %s, held out" % (", ".join(n for n in names if n != held), held),
        "training: %d decisions from %d clips of %.0f s" % (len(ytr), 160 * len(CLASSES), CLIP_S),
        "training accuracy: %.1f %%" % (100 * np.mean(ptr == ytr)),
        "held-out accuracy, per 1 s decision: %.1f %% of %d" % (100 * np.mean(pte == yte), len(yte)),
        "held-out accuracy, per 6 s clip (majority of its decisions): %.1f %% of %d" % (
            100 * np.mean(clip_ok), len(clip_ok)),
        "",
        "held-out confusion (rows: true scene, columns: decided):",
        confusion(yte, pte),
        "",
        "synthetic scenes only (text-to-speech, generated noise and music): this shows the architecture, it",
        "is not a validated classifier.",
    ]
    text = "\n".join(report)
    print(text)
    with open(os.path.join(outdir, "report.txt"), "w", newline="\n") as f:
        f.write(text + "\n")
    w1, b1, w2, b2 = params
    with open(os.path.join(outdir, "scene_model.h"), "w", newline="\n") as f:
        f.write("/* scene_model.h - written by scene/train.py; do not edit. %s */\n" % text.splitlines()[4])
        f.write("#ifndef SCENE_MODEL_H\n#define SCENE_MODEL_H\n")
        f.write("#define SCENE_NCLASS %d\n#define SCENE_HIDDEN %d\n" % (len(CLASSES), HIDDEN))
        f.write("static const char *const scene_class[SCENE_NCLASS] = {%s};\n" % ", ".join(
            '"%s"' % c for c in CLASSES))
        f.write("/* features: %s */\n" % ", ".join(FEATURES))
        f.write(carr("scene_mean", mean) + carr("scene_sd", sd))
        f.write(carr("scene_w1", w1) + carr("scene_b1", b1) + carr("scene_w2", w2) + carr("scene_b2", b2))
        f.write("#endif\n")


if __name__ == "__main__":
    main()
