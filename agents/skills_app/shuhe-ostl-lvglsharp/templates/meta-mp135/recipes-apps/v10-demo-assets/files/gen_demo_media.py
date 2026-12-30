#!/usr/bin/env python3
"""Generate small, legally redistributable demo WAV + 800x480 RGB565 clip."""
import math, os, struct, sys, wave

W, H, FPS, SECONDS = 800, 480, 15, 3
RATE = 48000

def write_wav(path):
    n = RATE * SECONDS
    notes = [523.25, 659.25, 783.99, 1046.50, 783.99, 659.25]
    with wave.open(path, 'wb') as w:
        w.setnchannels(2); w.setsampwidth(2); w.setframerate(RATE)
        chunks = []
        for i in range(n):
            t = i / RATE
            step = min(len(notes) - 1, int(t / (SECONDS / len(notes))))
            f = notes[step]
            local = t - step * (SECONDS / len(notes))
            env = min(1.0, local / 0.015) * math.exp(-3.0 * local)
            edge = min(1.0, t / 0.03, (SECONDS - t) / 0.08)
            env *= max(0.0, edge)
            v = 0.32 * env * (math.sin(2 * math.pi * f * t) + 0.25 * math.sin(4 * math.pi * f * t))
            l = int(max(-1.0, min(1.0, v)) * 16000)
            r = int(max(-1.0, min(1.0, v * 0.92)) * 16000)
            chunks.append(struct.pack('<hh', l, r))
        w.writeframes(b''.join(chunks))

def rgb565(r, g, b):
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)

def write_video(path):
    frames = FPS * SECONDS
    bands = [(0xE6, 0x3C, 0x50), (0xF0, 0x8A, 0x3C), (0xF5, 0xD0, 0x4A), (0x52, 0xD1, 0x7A),
             (0x3B, 0xB8, 0xE8), (0x6E, 0x6B, 0xE8), (0xB4, 0x5C, 0xE8)]
    bw = W // len(bands)
    with open(path, 'wb', buffering=1024 * 1024) as f:
        for fi in range(frames):
            phase = fi / frames
            off = int(phase * W) % W
            # scrolling color bars row with gentle brightness pulse
            seg = []
            for bi, (r, g, b) in enumerate(bands):
                k = 0.72 + 0.28 * math.sin(2 * math.pi * (phase + bi / len(bands)))
                px = struct.pack('<H', rgb565(int(r * k), int(g * k), int(b * k)))
                seg.append(px * bw)
            base = b''.join(seg)
            base += base[:W * 2 - len(base)]
            row = base[off * 2:] + base[:off * 2]
            # dark gradient header/footer + moving white scan line + progress bar
            for y in range(H):
                fade = 0.55 + 0.45 * math.sin(math.pi * y / (H - 1))
                if y < 70:
                    s = int((y / 70.0) * 255)
                    rcol = struct.pack('<H', rgb565(s // 3, s // 4, s // 2)) * W
                    f.write(rcol); continue
                if y > H - 70:
                    s = int(((H - y) / 70.0) * 255)
                    rcol = struct.pack('<H', rgb565(s // 4, s // 4, s // 2)) * W
                    f.write(rcol); continue
                if y in (72, 73) or y in (H - 72, H - 73):
                    f.write(struct.pack('<H', rgb565(240, 246, 255)) * W); continue
                f.write(row)
            # moving highlight line: compute vertical position and patch after writing? easier write in pass above
            # progress bar is encoded by rewriting footer rows at this offset
            filled = int((W - 80) * (fi + 1) / frames)
            for y in range(H - 36, H - 28):
                f.seek((fi * H + y) * W * 2)
                bar = struct.pack('<H', rgb565(0, 255, 136)) * filled + struct.pack('<H', rgb565(17, 33, 55)) * (W - 80 - filled)
                f.write(struct.pack('<H', rgb565(18, 24, 38)) * 40 + bar + struct.pack('<H', rgb565(18, 24, 38)) * 40)
            # moving white scan line
            sy = 80 + int((H - 170) * abs(((fi / 15.0) % 2.0) - 1.0))
            f.seek((fi * H + sy) * W * 2)
            f.write(struct.pack('<H', rgb565(255, 255, 255)) * W)
            f.seek((fi + 1) * H * W * 2)

def main():
    out = sys.argv[1] if len(sys.argv) > 1 else '.'
    os.makedirs(out, exist_ok=True)
    write_wav(os.path.join(out, 'demo_chime.wav'))
    write_wav(os.path.join(out, 'video.wav'))
    write_video(os.path.join(out, 'video.rgb565'))

if __name__ == '__main__':
    main()
