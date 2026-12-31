using System.Diagnostics;
using System.Runtime.InteropServices;

namespace LvglSharpDemo;

/// <summary>
/// Procedural chiptune/ambient sound for Starry Night Pilot.
/// A dedicated thread renders 48 kHz stereo S16LE PCM (engine, wind, pad,
/// bass, twinkling bells, cannon, explosions) and streams it into the V10
/// PWM DAC through `aplay -D hw:PWMDAC,0`. If the ALSA card or aplay is not
/// available the game keeps running silently.
/// </summary>
internal sealed class GameAudio : IDisposable
{
    private const int Rate = 48000;          // PWM DAC hardware rate
    private const int SynthRate = 16000;     // chiptune synthesis rate (3x zero-order upsample)
    private const int SynthFrames = 512;     // 32 ms per chunk
    private const int OutFrames = SynthFrames * 3;
    private const int TableSize = 2048;

    private readonly float[] _sin = new float[TableSize];
    private readonly float[] _noiseTable = new float[4096];
    private Thread? _thread;
    private volatile bool _running;
    private Process? _proc;
    private Stream? _aplay;
    private FileStream? _tee;
    private int _started;

    // live state written by the UI thread
    private volatile float _speed = 27f;
    private volatile float _boost;
    private volatile float _manual;
    private int _fireEvents, _boomEvents, _scoreEvents, _modeEvents;

    public bool Active { get; private set; }
    public string Status { get; private set; } = "not started";

    public GameAudio()
    {
        for (int i = 0; i < TableSize; i++) _sin[i] = MathF.Sin(i * (MathF.PI * 2f / TableSize));
        uint s = 0x1234567u;
        for (int i = 0; i < _noiseTable.Length; i++)
        {
            s ^= s << 13; s ^= s >> 17; s ^= s << 5;
            _noiseTable[i] = ((int)s >> 8) * (1f / 8388608f);
        }
    }

    public void UpdateState(float speed, float boost, bool manual)
    {
        _speed = speed; _boost = boost; _manual = manual ? 1f : 0f;
    }
    public void Fire() => Interlocked.Increment(ref _fireEvents);
    public void Explosion() => Interlocked.Increment(ref _boomEvents);
    public void Score() => Interlocked.Increment(ref _scoreEvents);
    public void ModeSwitch() => Interlocked.Increment(ref _modeEvents);

    public void Start()
    {
        if (Interlocked.Exchange(ref _started, 1) != 0) return;
        _running = true;
        _thread = new Thread(AudioLoop) { IsBackground = true, Name = "starry-audio" };
        _thread.Start();
    }

    private static bool CardPresent()
    {
        try { return File.Exists("/proc/asound/cards") && File.ReadAllText("/proc/asound/cards").Contains("PWMDAC", StringComparison.Ordinal); }
        catch { return false; }
    }

    private void AudioLoop()
    {
        try
        {
            if (!CardPresent() && File.Exists("/root/pwm-dac-load.sh"))
            {
                try
                {
                    using var loader = Process.Start(new ProcessStartInfo("/bin/sh", "/root/pwm-dac-load.sh") { UseShellExecute = false });
                    loader?.WaitForExit(1500);
                }
                catch { }
            }
            if (!CardPresent() || !File.Exists("/usr/bin/aplay"))
            {
                Status = "no PWMDAC/aplay";
                Active = false;
                return;
            }

            var psi = new ProcessStartInfo
            {
                FileName = "/usr/bin/aplay",
                UseShellExecute = false,
                RedirectStandardInput = true,
                CreateNoWindow = true,
            };
            foreach (var a in new[] { "-q", "-D", "hw:PWMDAC,0", "-t", "raw", "-f", "S16_LE", "-c", "2", "-r", "48000", "-B", "200000", "-" }) psi.ArgumentList.Add(a);
            _proc = Process.Start(psi);
            _aplay = _proc?.StandardInput.BaseStream;
            if (_proc == null || _aplay == null)
            {
                Status = "aplay start failed";
                Active = false;
                return;
            }
            try
            {
                var dump = Environment.GetEnvironmentVariable("LVGLSHARP_AUDIO_TEE");
                if (!string.IsNullOrWhiteSpace(dump)) _tee = new FileStream(dump, FileMode.Create, FileAccess.Write, FileShare.Read);
            }
            catch { _tee = null; }
            Active = true;
            Status = "playing hw:PWMDAC,0 48k stereo";
            Console.WriteLine("lvglsharp-demo: procedural audio started -> aplay -D hw:PWMDAC,0 (48 kHz stereo)");
            RenderLoop();
        }
        catch (Exception ex)
        {
            Status = "audio error: " + ex.Message;
            Console.Error.WriteLine("lvglsharp-demo: audio disabled: " + ex.Message);
            Active = false;
        }
        finally
        {
            try { _aplay?.Flush(); } catch { }
            try { _aplay?.Close(); } catch { }
            try { _tee?.Flush(); _tee?.Dispose(); } catch { }
            try { if (_proc != null && !_proc.HasExited && !_proc.WaitForExit(400)) _proc.Kill(true); } catch { }
            _proc?.Dispose();
            _proc = null; _aplay = null; _tee = null; Active = false;
        }
    }

    // --------------------------------------------------------------- synth
    private static readonly float[][] ChordNotes =
    {
        new[] { 123.47f, 185.00f, 293.66f },  // Bm
        new[] {  98.00f, 146.83f, 246.94f },  // G
        new[] { 146.83f, 220.00f, 369.99f },  // D
        new[] { 110.00f, 164.81f, 277.18f },  // A
    };
    private static readonly float[] ChordBass = { 61.74f, 49.00f, 73.42f, 55.00f };
    private static readonly float[][] ChordBells =
    {
        new[] { 987.77f, 1174.66f, 1479.98f, 880.00f, 1318.51f, 1760.00f },
        new[] { 783.99f, 987.77f, 1174.66f, 1318.51f, 1567.98f, 1975.53f },
        new[] { 880.00f, 1174.66f, 1479.98f, 1318.51f, 1760.00f, 2349.32f },
        new[] { 880.00f, 1108.73f, 1318.51f, 987.77f, 1760.00f, 2217.46f },
    };

    private sealed class BellVoice
    {
        public float Phase, Inc, Amp, Pan, Decay;
        public bool Active;
    }

    private void RenderLoop()
    {
        var pcm = new short[OutFrames * 2];
        var bytes = new byte[OutFrames * 4];
        var bells = new BellVoice[6];
        for (int i = 0; i < bells.Length; i++) bells[i] = new BellVoice();

        float engPhase = 0, engLfo = 0;
        float padPhase0 = 0, padPhase1 = 0, padPhase2 = 0;
        float padCur0 = ChordNotes[0][0], padCur1 = ChordNotes[0][1], padCur2 = ChordNotes[0][2];
        float padTgt0 = padCur0, padTgt1 = padCur1, padTgt2 = padCur2;
        float bassPhase = 0, bassCur = ChordBass[0], bassTgt = bassCur;
        int chord = 0;
        float chordTimer = 0f, bellTimer = 0.2f;
        float cannonEnv = 0f, cannonPhase = 0f, cannonLp = 0f;
        float boomEnv = 0f, boomPhase = 0f, boomLp = 0f;
        float chirpEnv = 0f, chirpPhase = 0f, chirpFreq = 480f;
        float time = 0f, fadeIn = 0f;
        uint noiseIdx = 0x9E3779B9u, noteSeed = 0x13579BDFu;
        const float invRate = 1f / SynthRate;
        const float Master = 0.92f;
        const float ChordLen = 5.0f;

        while (_running)
        {
            float speed = _speed, boost = _boost, manual = _manual;
            float incEngineBase = 58f + (speed - 27f) * 1.9f + boost * 26f;
            int nFire = Interlocked.Exchange(ref _fireEvents, 0);
            int nBoom = Interlocked.Exchange(ref _boomEvents, 0);
            int nScore = Interlocked.Exchange(ref _scoreEvents, 0);
            int nMode = Interlocked.Exchange(ref _modeEvents, 0);
            if (nFire > 0) cannonEnv = MathF.Min(1.15f, MathF.Max(cannonEnv, 0.9f) + 0.16f * (nFire - 1));
            if (nBoom > 0) boomEnv = MathF.Min(1.5f, MathF.Max(boomEnv, 1.0f) + 0.25f * (nBoom - 1));
            if (nMode > 0) { chirpEnv = 1f; chirpPhase = 0f; chirpFreq = manual > 0.5f ? 520f : 820f; }
            if (nScore > 0)
            {
                int k = Math.Min(2, nScore);
                for (int j = 0; j < k; j++)
                {
                    var v = bells[j == 0 ? 4 : 5];
                    v.Active = true; v.Phase = 0f; v.Inc = (j == 0 ? 1318.51f : 1975.53f) * invRate; v.Amp = 0.11f; v.Pan = j == 0 ? -0.35f : 0.35f; v.Decay = 0.99945f;
                }
            }

            // chord clock: 5.0 s per chord, breathing envelope
            chordTimer += SynthFrames * invRate;
            if (chordTimer >= ChordLen)
            {
                chordTimer -= ChordLen;
                chord = (chord + 1) & 3;
                padTgt0 = ChordNotes[chord][0]; padTgt1 = ChordNotes[chord][1]; padTgt2 = ChordNotes[chord][2];
                bassTgt = ChordBass[chord];
            }
            float chordFrac = chordTimer / ChordLen;
            float chordGate = Math.Clamp(MathF.Min(chordFrac * 14f, (1f - chordFrac) * 9f), 0f, 1f);

            // twinkling bells scheduler
            bellTimer -= SynthFrames * invRate;
            if (bellTimer <= 0f)
            {
                bellTimer = 0.30f + NextRand(ref noteSeed) * 0.17f;
                BellVoice? slot = null;
                for (int i = 0; i < 4; i++) if (!bells[i].Active) { slot = bells[i]; break; }
                slot ??= bells[0];
                int note = (int)(NextRand(ref noteSeed) * ChordBells[chord].Length) % ChordBells[chord].Length;
                slot.Active = true; slot.Phase = 0f; slot.Inc = ChordBells[chord][note] * invRate; slot.Amp = 0.060f; slot.Decay = 0.99968f;
                slot.Pan = (NextRand(ref noteSeed) * 2f - 1f) * 0.6f;
            }
            float kGlide = 1f - 0.05f;
            padCur0 = padTgt0 + (padCur0 - padTgt0) * kGlide;
            padCur1 = padTgt1 + (padCur1 - padTgt1) * kGlide;
            padCur2 = padTgt2 + (padCur2 - padTgt2) * kGlide;
            bassCur = bassTgt + (bassCur - bassTgt) * kGlide;

            float padInc0 = padCur0 * (1f + 0.12f * MathF.Sin(time * 0.7f)) * invRate;
            float padInc1 = padCur1 * (1f + 0.12f * MathF.Sin(time * 0.9f + 1f)) * invRate;
            float padInc2 = padCur2 * (1f + 0.12f * MathF.Sin(time * 0.8f + 2f)) * invRate;
            float bassInc = bassCur * invRate;
            float engInc = incEngineBase * invRate;
            float lfoInc = 17f * invRate;
            float padAmp = 0.060f * (0.35f + 0.65f * chordGate);
            float bassAmp = 0.050f + 0.020f * chordGate;
            float engAmpBase = (0.085f + 0.070f * boost) * (0.9f + 0.1f * manual);
            float windAmp = 0.024f + 0.060f * boost;
            float fadeStep = invRate * 2f;

            for (int n = 0; n < SynthFrames; n++)
            {
                time += invRate;
                if (fadeIn < 1f) fadeIn = MathF.Min(1f, fadeIn + fadeStep);

                // ---- engine + wind
                engPhase += engInc; if (engPhase >= 1f) engPhase -= 1f;
                engLfo += lfoInc; if (engLfo >= 1f) engLfo -= 1f;
                int ei = (int)(engPhase * TableSize) & (TableSize - 1);
                float engTone = _sin[ei] + 0.34f * _sin[(ei * 2) & (TableSize - 1)] + 0.16f * _sin[(ei * 3) & (TableSize - 1)];
                float putter = 0.82f + 0.18f * _sin[(int)(engLfo * TableSize) & (TableSize - 1)];
                float center = engTone * engAmpBase * putter;

                noiseIdx = noiseIdx * 1664525u + 1013904223u;
                center += _noiseTable[(noiseIdx >> 20) & 4095] * windAmp;

                // ---- pad + bass
                padPhase0 += padInc0; if (padPhase0 >= 1f) padPhase0 -= 1f;
                padPhase1 += padInc1; if (padPhase1 >= 1f) padPhase1 -= 1f;
                padPhase2 += padInc2; if (padPhase2 >= 1f) padPhase2 -= 1f;
                float pad = (_sin[(int)(padPhase0 * TableSize) & (TableSize - 1)]
                           + 0.72f * _sin[(int)(padPhase1 * TableSize) & (TableSize - 1)]
                           + 0.56f * _sin[(int)(padPhase2 * TableSize) & (TableSize - 1)]) * padAmp;
                bassPhase += bassInc; if (bassPhase >= 1f) bassPhase -= 1f;
                int bi = (int)(bassPhase * TableSize) & (TableSize - 1);
                center += (_sin[bi] + 0.22f * _sin[(bi * 2) & (TableSize - 1)]) * bassAmp;

                // ---- bells / chimes (only active voices)
                float bellL = 0f, bellR = 0f;
                for (int i = 0; i < 6; i++)
                {
                    var b = bells[i];
                    if (!b.Active) continue;
                    b.Phase += b.Inc; if (b.Phase >= 1f) b.Phase -= 1f;
                    int idx = (int)(b.Phase * TableSize) & (TableSize - 1);
                    float tone = (_sin[idx] + 0.22f * _sin[(idx * 2) & (TableSize - 1)]) * b.Amp;
                    bellL += tone * (0.5f - 0.5f * b.Pan);
                    bellR += tone * (0.5f + 0.5f * b.Pan);
                    b.Amp *= b.Decay;
                    if (b.Amp < 0.0008f) b.Active = false;
                }

                // ---- cannon
                if (cannonEnv > 0.001f)
                {
                    cannonPhase += (85f + 85f * cannonEnv) * invRate; if (cannonPhase >= 1f) cannonPhase -= 1f;
                    float cn = _noiseTable[(noiseIdx >> 18) & 4095];
                    cannonLp += (cn - cannonLp) * 0.4f;
                    center += (cannonLp * 0.9f + _sin[(int)(cannonPhase * TableSize) & (TableSize - 1)] * 0.7f) * cannonEnv * 0.27f;
                    cannonEnv *= 0.99844f;
                }

                // ---- explosion
                if (boomEnv > 0.001f)
                {
                    boomPhase += 58f * invRate; if (boomPhase >= 1f) boomPhase -= 1f;
                    float bn = _noiseTable[(noiseIdx >> 16) & 4095];
                    boomLp += (bn - boomLp) * 0.18f;
                    center += (boomLp * 1.25f + _sin[(int)(boomPhase * TableSize) & (TableSize - 1)] * 0.8f) * boomEnv * 0.34f;
                    boomEnv *= 0.99958f;
                }

                // ---- mode switch chirp
                if (chirpEnv > 0.001f)
                {
                    float f = chirpFreq + (manual > 0.5f ? 1f : -1f) * 380f * (1f - chirpEnv);
                    chirpPhase += f * invRate; if (chirpPhase >= 1f) chirpPhase -= 1f;
                    center += _sin[(int)(chirpPhase * TableSize) & (TableSize - 1)] * chirpEnv * 0.085f;
                    chirpEnv *= 0.99875f;
                }

                float l = (center + pad + bellL) * Master * fadeIn;
                float r = ((center + pad) * 0.95f + bellR) * Master * fadeIn;
                l = l / (1f + MathF.Abs(l) * 0.55f);
                r = r / (1f + MathF.Abs(r) * 0.55f);
                if (l > 1f) l = 1f; else if (l < -1f) l = -1f;
                if (r > 1f) r = 1f; else if (r < -1f) r = -1f;
                short sl = (short)(l * 30000f), sr = (short)(r * 30000f);
                int o = n * 6;
                pcm[o] = sl; pcm[o + 1] = sr;
                pcm[o + 2] = sl; pcm[o + 3] = sr;
                pcm[o + 4] = sl; pcm[o + 5] = sr;
            }

            Buffer.BlockCopy(pcm, 0, bytes, 0, bytes.Length);
            try
            {
                _aplay!.Write(bytes, 0, bytes.Length);
                _aplay.Flush();
            }
            catch (Exception ex)
            {
                Status = "audio write stopped: " + ex.Message;
                Console.Error.WriteLine("lvglsharp-demo: audio stream stopped: " + ex.Message);
                break;
            }
            if (_tee != null)
            {
                // Optional capture tee must never break the live audio stream (e.g. /tmp full).
                try { _tee.Write(bytes, 0, bytes.Length); }
                catch { try { _tee.Dispose(); } catch { } _tee = null; }
            }
        }
    }

    private static float NextRand(ref uint state)
    {
        state ^= state << 13; state ^= state >> 17; state ^= state << 5;
        return (state & 0xFFFFFF) / 16777216f;
    }

    public void Dispose()
    {
        _running = false;
        try { _thread?.Join(400); } catch { }
        try { _aplay?.Close(); } catch { }
        try { if (_proc != null && !_proc.HasExited && !_proc.WaitForExit(300)) _proc.Kill(true); } catch { }
    }
}
