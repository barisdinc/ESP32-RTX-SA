"""
Reads the receiver's debug stream (an image built with make DEFS="-DRX_DEBUG=1", packet format in src/rx.c) from the board's
native USB port: prints the status, the strongest audio tone and the strongest line of the IQ around the station; optionally
saves a spectrum and waterfall (PNG, needs matplotlib) and the audio (WAV).

    python3 tools/rx_debug.py [PORT [SECONDS [PNG [WAV]]]]      defaults: /dev/ttyACM0, 4 s

The port has data only while the board receives (not during a CQ call or while PTT is held).
"""
import os, struct, sys, termios, time
import numpy as np

port = sys.argv[1] if len(sys.argv) > 1 else "/dev/ttyACM0"
secs = float(sys.argv[2]) if len(sys.argv) > 2 else 4
png = sys.argv[3] if len(sys.argv) > 3 else None
wav = sys.argv[4] if len(sys.argv) > 4 else None
PWM_MID, PWM_SPAN = 1 << 12, (1 << 12) * 15 // 16
AFS = 15625
FS = 31250.0
MODES = ["CW", "CW-P", "USB", "LSB", "AM", "FM"]  # settings.h; rx.c gets CW for CW-P
CENTER = {2: 1500, 3: -1500}

fd = os.open(port, os.O_RDWR | os.O_NOCTTY)
a = termios.tcgetattr(fd)
a[0] = a[1] = a[3] = 0
a[6][termios.VMIN], a[6][termios.VTIME] = 0, 1
termios.tcsetattr(fd, termios.TCSANOW, a)
termios.tcflush(fd, termios.TCIFLUSH)

buf, end = b"", time.time() + secs
while time.time() < end:
    buf += os.read(fd, 65536)
os.close(fd)

iq, au, status, spec, seqs, i = [], [], [], [], [], 0
while i + 64 <= len(buf):
    tag = buf[i:i + 4]
    if tag == b"RXIQ":
        seqs.append(struct.unpack_from("<I", buf, i + 4)[0])
        iq.append(np.frombuffer(buf, "<f4", 14, i + 8))
        i += 64
    elif tag == b"RXAU":
        seqs.append(struct.unpack_from("<I", buf, i + 4)[0])
        au.append(np.frombuffer(buf, "<u2", 28, i + 8))
        i += 64
    elif tag == b"RXST":
        seqs.append(struct.unpack_from("<I", buf, i + 4)[0])
        status.append(struct.unpack_from("<IIiIIIIfIII7H", buf, i + 4))
        i += 64
    elif tag == b"RXSP":
        seqs.append(struct.unpack_from("<I", buf, i + 4)[0])
        spec.append(struct.unpack_from("<5I", buf, i + 8))
        i += 64
    else:
        i += 1
print(f"{len(buf)} bytes, {len(iq)} IQ packets, {len(au)} audio packets, {len(status)} status")
if seqs:
    gaps = int(np.sum(np.diff(np.array(seqs, dtype=np.int64)) != 1))
    print(f"sequence gaps (USB): {gaps}")
for s in status[-4:]:
    seq, dial, off, mode, lost, dropped, slips, power, n, alost, switch_us, *why = s
    db = 10 * np.log10(power) if power > 0 else -999
    print(f"dial {dial/1e6:.6f} MHz, offset {off} Hz, {MODES[mode] if mode < len(MODES) else mode}, input {db:.1f} dBFS ({n} samples), "
          f"lost {lost}, audio lost {alost}, dropped {dropped}, slips {slips}, TX end to RX start {switch_us / 1000:.1f} ms")
    print(f"  runs {why[6]}; stopped (ticks): PTT {why[0]}, paddle {why[1]}, save {why[2]}, retune {why[3]}; PLL not locked "
          f"{why[4]}; last run that ended by itself: code {why[5]}")
if len(spec) > 1:  # one after each status packet, every 0.25 s
    (l0, b0, r0, s0, *_), (l1, b1, r1, s1, mx) = spec[0], spec[-1]
    t = (len(spec) - 1) * 0.25
    print(f"spectrum: {(l1 - l0) / t:.1f} lines/s, {(b1 - b0) / t:.1f} blocks/s, {r1 - r0} resyncs, {(s1 - s0) / t:.0f} core 1 "
          f"steps/s, longest step {mx / 240:.1f} us")
if au:
    x = (np.concatenate(au).astype(np.float64) - PWM_MID) / PWM_SPAN
    m = 8192
    if len(x) >= m:
        sp = np.mean([np.abs(np.fft.rfft(x[k * m:(k + 1) * m] * np.hanning(m))) ** 2 for k in range(len(x) // m)], axis=0)
        fa = np.fft.rfftfreq(m, 1 / AFS)
        sdb = 10 * np.log10(sp + 1e-30)
        k = int(np.argmax(sdb[5:])) + 5
        print(f"audio {len(x)/AFS:.1f} s, rms {np.sqrt(np.mean(x**2)):.3f} of full scale, peak {np.max(np.abs(x)):.3f}, "
              f"strongest {fa[k]:.0f} Hz, {sdb[k] - np.median(sdb):.1f} dB above the median")
    if wav:
        import wave
        with wave.open(wav, "wb") as wf:
            wf.setnchannels(1); wf.setsampwidth(2); wf.setframerate(AFS)
            wf.writeframes((np.clip(x, -1, 1) * 32767).astype("<i2").tobytes())
        print("saved", wav)
if not iq or not status:
    sys.exit(1)
dial, mode = status[-1][1], status[-1][3]
z = np.concatenate(iq).astype(np.float64)
z = z[0::2] + 1j * z[1::2]
n = 4096
segs = len(z) // n
if not segs:
    sys.exit("too few samples")
w = np.hanning(n)
spec = np.mean([np.abs(np.fft.fftshift(np.fft.fft(z[k * n:(k + 1) * n] * w))) ** 2 for k in range(segs)], axis=0)
f = np.fft.fftshift(np.fft.fftfreq(n, 1 / FS))
db = 10 * np.log10(spec / (np.sum(w) ** 2) + 1e-30)
k = int(np.argmax(db))
rf0 = dial + CENTER.get(mode, 0)  # what sits at 0 Hz
print(f"0 Hz = {rf0/1e6:.6f} MHz; peak {f[k]:+.0f} Hz = {(rf0 + f[k])/1e6:.6f} MHz, {db[k]:.1f} dBFS, "
      f"{db[k] - np.median(db):.1f} dB above the median floor ({np.median(db):.1f} dBFS)")
if png:
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    fig, ax = plt.subplots(2, 1, figsize=(10, 7))
    ax[0].plot((rf0 + f) / 1e6, db)
    ax[0].set_xlabel("MHz")
    ax[0].set_ylabel("dBFS")
    ax[0].grid(True)
    ax[0].set_title(f"rx.c after the oscillator, {MODES[mode]}, dial {dial/1e6:.6f} MHz")
    rows = min(segs * 4, 400)
    m = 1024
    wf = np.array([20 * np.log10(np.abs(np.fft.fftshift(np.fft.fft(z[r * m:(r + 1) * m] * np.hanning(m)))) + 1e-12)
                   for r in range(min(rows, len(z) // m))])
    ax[1].imshow(wf, aspect="auto", extent=[(rf0 - FS / 2) / 1e6, (rf0 + FS / 2) / 1e6, len(wf), 0],
                 vmin=np.median(wf) - 10, vmax=np.max(wf))
    ax[1].set_xlabel("MHz")
    fig.tight_layout()
    fig.savefig(png)
    print("saved", png)
