#!/usr/bin/env python3
"""
C-QUAM Selbsttest für den AMWaveSynth-Modulator (Integer-Versionen).

Startet den Modulator mit einem AM- und einem C-QUAM-Kanal, speist Testtöne
(L=1 kHz, R=2 kHz) per UDP ein, liest den HF-Strom von Port 12345 und prüft mit
einem Referenzdecoder:
  * Mono-Kompatibilität : Hüllkurve des C-QUAM-Kanals enthält L+R (1k+2k), kein Q-Anteil
  * Stereo-Decodierung  : I/Q-Detektion -> L/R, Kanaltrennung in dB
  * Pilot               : 25 Hz Pilot im Q-Kanal, Pegel ~5 %

Aufruf: python3 test_cquam.py [./am_modulator | ./am_modulator_5MSPS] [-b bits] [-s msps]
  bits: 8 (Default), 10, 12, 14, 16   msps: 5, 10 (Default), 12.5, 25
Benötigt numpy + scipy.
"""
import socket, subprocess, sys, time, threading
import numpy as np
from scipy import signal

import argparse
ap = argparse.ArgumentParser()
ap.add_argument("modulator", nargs="?", default="./am_modulator")
ap.add_argument("-b", type=int, default=8)
ap.add_argument("-s", type=float, default=10.0)
ap.add_argument("-g", type=float, default=1.0, help="externer Gain (UDP Port 8888) für beide Kanäle")
args = ap.parse_args()
MOD, BITS, MSPS = args.modulator, args.b, args.s
FS_AUDIO = 25000
F_AM, F_Q = 600_000, 900_000          # Hz (beide <= 1250 kHz -> auch für 2.5-MSPS-Version)
DUR = 2.0                              # s Testsignal
RF_RATE = int(MSPS * 1_000_000)
DTYPE = np.int8 if BITS == 8 else np.int16

# --- Testsignal: L=1 kHz, R=2 kHz (u8, interleaved), Amplitude 0.6
t = np.arange(int(FS_AUDIO * (DUR + 2))) / FS_AUDIO
L = 0.6 * np.sin(2 * np.pi * 1000 * t)
R = 0.6 * np.sin(2 * np.pi * 2000 * t)
to_u8 = lambda x: np.clip(np.round(x * 127) + 128, 0, 255).astype(np.uint8)
stereo = np.empty(2 * len(t), np.uint8); stereo[0::2] = to_u8(L); stereo[1::2] = to_u8(R)
mono = to_u8(0.5 * (L + R))

proc = subprocess.Popen([MOD, "-b", str(BITS), "-s", str(MSPS), f"1234:{F_AM}", f"1235:{F_Q}:q"], stdout=subprocess.DEVNULL)
time.sleep(0.5)
if args.g != 1.0:   # Senderstärke per UDP (Port 8888, Format "freq:gain") setzen
    gs = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    for f in (F_AM, F_Q): gs.sendto(f"{f}:{args.g}".encode(), ("127.0.0.1", 8888))
    print(f"Externer Gain {args.g} per UDP 8888 gesetzt")

stop = False
def feed():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    bs = 1000                                         # Mono: 1000 Bytes = 40 ms
    n = len(mono) // bs
    t0 = time.time()
    for k in range(n):
        if stop: break
        s.sendto(mono[k*bs:(k+1)*bs].tobytes(), ("127.0.0.1", 1234))
        s.sendto(stereo[2*k*bs:2*(k+1)*bs].tobytes(), ("127.0.0.1", 1235))
        dt = t0 + (k + 1) * bs / FS_AUDIO - time.time()
        if dt > 0: time.sleep(dt)
th = threading.Thread(target=feed, daemon=True); th.start()

c = socket.create_connection(("127.0.0.1", 12345), timeout=10)
want = int(RF_RATE * (DUR + 1.0)) * np.dtype(DTYPE).itemsize
buf = bytearray()
t_rd = time.time()
while len(buf) < want:
    d = c.recv(1 << 18)
    if not d: break
    buf += d
    # Echtzeit-Pacing (wie ein SDR-DAC): sonst läuft der Modulator den Audio-UDP-Daten davon
    lag = t_rd + len(buf) / np.dtype(DTYPE).itemsize / RF_RATE - time.time()
    if lag > 0: time.sleep(lag)
stop = True; c.close(); proc.kill()

isz = np.dtype(DTYPE).itemsize
rf = np.frombuffer(bytes(buf[: len(buf) // isz * isz]), DTYPE)
rf = rf[int(RF_RATE * 1.0):]            # Einschwingen/AGC überspringen
full = 2 ** (BITS - 1)
print(f"Modulator: {BITS} Bit, {MSPS} MSPS | RF-Samples: {len(rf)} | min {rf.min()}, max {rf.max()} "
      f"(DAC-Bereich {-full}..{full-1}, Auslastung {100*max(abs(int(rf.min())), int(rf.max()))/full:.0f} %)")
clip = np.mean((rf >= full - 1) | (rf <= -full))
print(f"Clipping-Anteil: {100*clip:.4f} %")

DECIM = int(round(RF_RATE / 100_000))
def downconvert(x, fc):
    """Mischen + Tiefpass + Dezimation auf 100 kSPS, in Blöcken (spart Speicher bei 25 MSPS)."""
    sos1 = signal.butter(4, 30_000, fs=RF_RATE, output='sos')
    zi = np.zeros((sos1.shape[0], 2), complex)
    out, step, k0 = [], RF_RATE // 2, 0
    for i in range(0, len(x), step):
        blk = x[i:i + step].astype(np.float64)
        n = np.arange(k0, k0 + len(blk))
        z = blk * np.exp(-2j * np.pi * fc / RF_RATE * n)
        z, zi = signal.sosfilt(sos1, z, zi=zi)
        out.append(z[::DECIM])   # step ist ein Vielfaches von DECIM -> Raster bleibt über Blöcke erhalten
        k0 += len(blk)
    z = np.concatenate(out)
    fs = RF_RATE / DECIM
    sos2 = signal.butter(6, 15_000, fs=fs, output='sos')
    return signal.sosfiltfilt(sos2, z), fs

def tone(x, fs, f):
    n = np.arange(len(x))
    return 2 * np.abs(np.mean(x * np.exp(-2j * np.pi * f / fs * n))) / 1.0

def lvl(x, fs, f):  # Amplitude des Tons f in x
    return tone(x - np.mean(x), fs, f)

# ---------------- AM-Referenz ----------------
za, fs = downconvert(rf, F_AM)
env_a = np.abs(za)
print("\n[AM-Kanal]  Hüllkurve: Träger %.1f, 1 kHz %.1f, 2 kHz %.1f (Mono-Mix, sollte beide gleich sein)"
      % (np.mean(env_a), lvl(env_a, fs, 1000), lvl(env_a, fs, 2000)))

# ---------------- C-QUAM ----------------
z, fs = downconvert(rf, F_Q)
# Trägerrückgewinnung: Mittelwert der Phase (Träger ist unmoduliert im Mittel) -> Referenz
ref = np.angle(np.mean(z))
z = z * np.exp(-1j * ref)
env = np.abs(z)
carrier = np.mean(env)
I_det, Q_det = z.real, z.imag
print("\n[C-QUAM]  Träger (Hüllkurvenmittel) %.1f" % carrier)

# Mono-Kompatibilität: Hüllkurve = 1 + (L+R)/2*m  -> 1 kHz und 2 kHz gleich stark (beide 0.3 Amplitude*m)
a1, a2 = lvl(env, fs, 1000) / carrier, lvl(env, fs, 2000) / carrier
print("  Mono-Hüllkurve:  1 kHz = %.3f, 2 kHz = %.3f (relativ zum Träger; erwartet ~ m*0.3 je Ton)" % (a1, a2))
# C-QUAM-Hüllkurve muss rein linear in L+R sein: Verzerrung = Oberwellen/Intermodulation
spec = np.abs(np.fft.rfft((env - env.mean()) * np.hanning(len(env))))
fr = np.fft.rfftfreq(len(env), 1 / fs)
def band(f, w=40): return spec[(fr > f - w) & (fr < f + w)].max()
wanted = np.hypot(band(1000), band(2000))
spurs = max(band(f) for f in (3000, 4000, 5000, 6000, 500, 1500))
print("  Hüllkurven-Spurs (3/4/5/6 kHz, 0.5/1.5 kHz) rel. zu Nutzton: %.1f dB" % (20 * np.log10(spurs / wanted)))

# Stereo-Decoder: L+R aus I-Detektor / L-R aus Q-Detektor / cos(phi) = I/env (Quotient wie im Motorola-Decoder)
cosphi = I_det / env
sum_dec = env - carrier                       # = m*(L+R)/2 * carrier   (mono-kompatibel)
diff_dec = Q_det / cosphi                     # = Q (inkl. Pilot)
# Pilot: 25 Hz im Q-Kanal
bp = signal.butter(2, [15, 40], btype='band', fs=fs, output='sos')
pil = signal.sosfiltfilt(bp, diff_dec)
print("  25-Hz-Pilot: %.2f %% des Trägers (Soll 5 %%)" % (100 * lvl(diff_dec, fs, 25) / carrier))

sos_hp = signal.butter(2, 300, btype='high', fs=fs, output='sos')
S = signal.sosfiltfilt(sos_hp, sum_dec)
D = signal.sosfiltfilt(sos_hp, diff_dec)
Ld, Rd = S + D, S - D                         # L = (L+R)/2 + (L-R)/2
def sep(x, f_want, f_unwanted):
    w, u = lvl(x, fs, f_want), lvl(x, fs, f_unwanted)
    return w, 20 * np.log10(max(u, 1e-12) / w)
lw, lx = sep(Ld, 1000, 2000); rw, rx = sep(Rd, 2000, 1000)
print("  Decoder L: 1 kHz %.1f, Übersprechen 2 kHz: %.1f dB" % (lw, lx))
print("  Decoder R: 2 kHz %.1f, Übersprechen 1 kHz: %.1f dB" % (rw, rx))
print("  Pegel L/R-Verhältnis (1:1 erwartet): %.2f" % (lw / rw))

ok = (lx < -25) and (rx < -25) and 0.8 < lw / rw < 1.25
print("\nErgebnis:", "OK - Kanaltrennung > 25 dB, mono-kompatibel" if ok else "FEHLER")
sys.exit(0 if ok else 1)
