using System.Runtime.InteropServices;
using LVGLSharp.Interop;
using static LVGLSharp.Interop.LVGL;

namespace LvglSharpDemo;

/// <summary>
/// "Starry Night Pilot" - a tiny 3D pixel-art flight game rendered into a low
/// resolution (400x240) RGB565 buffer and presented through an LVGL canvas.
/// All visuals (sky panorama, terrain, villages, cypresses, aircraft, ravens,
/// particles) are generated procedurally in managed code; no external assets.
/// </summary>
internal sealed unsafe class StarryNightGame
{
    public const int LW = 400, LH = 240;
    public const int FW = LW * 2, FH = LH * 2;

    // ---------------------------------------------------------------- palette
    private static ushort C(int r, int g, int b) =>
        (ushort)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));

    private static readonly ushort ColInk = C(6, 16, 38);
    private static readonly ushort ColCream = C(247, 231, 166);
    private static readonly ushort ColGold = C(255, 196, 84);
    private static readonly ushort ColOrange = C(238, 108, 46);
    private static readonly ushort ColCyan = C(111, 220, 235);
    private static readonly ushort ColHorizonFog = C(44, 83, 138);

    // ------------------------------------------------------------- LVGL canvas
    private lv_obj_t* _canvas;
    private GCHandle _loPin, _fbPin;
    private readonly ushort[] _loBuf = new ushort[LW * LH];
    private readonly ushort[] _fbBuf = new ushort[FW * FH];
    private ushort* _lo, _fb;
    private bool _attached;

    // --------------------------------------------------------------- timeline
    private float _time;
    private float _frameTime;
    public int FrameCount { get; private set; }
    public float LastRenderMs { get; private set; }
    public float LastUpdateMs { get; private set; }

    // ------------------------------------------------------------ sky panorama
    private const int PW = 1024, PH = 256, PMASK = PW - 1;
    private readonly ushort[] _pano = new ushort[PW * PH];
    private readonly float[] _colU = new float[LW];
    private readonly struct SkyStar { public readonly float U, V, R, Phase; public SkyStar(float u, float v, float r, float p) { U = u; V = v; R = r; Phase = p; } }
    private readonly SkyStar[] _skyStars =
    {
        new(495, 186, 4.6f, 0.0f), new(576, 173, 4.2f, 1.3f), new(690, 217, 4.8f, 2.1f),
        new(770, 198, 4.4f, 0.7f), new(914, 204, 5.0f, 2.9f), new(388, 197, 4.2f, 1.9f),
        new(298, 228, 4.6f, 0.4f), new(205, 201, 3.8f, 3.1f), new(92, 224, 4.4f, 1.1f),
        new(978, 178, 4.2f, 2.4f), new(447, 164, 3.6f, 0.9f), new(702, 158, 3.8f, 1.6f),
        new(24, 186, 4.0f, 2.6f), new(832, 240, 3.8f, 0.2f),
    };

    private struct Vortex { public float X, Y, R, S, Dir; }
    private static readonly Vortex[] Vortices =
    {
        new() { X = 552, Y = 223, R = 42, S = 1.25f, Dir = 1 },
        new() { X = 470, Y = 196, R = 27, S = 1.10f, Dir = -1 },
        new() { X = 352, Y = 214, R = 38, S = 1.20f, Dir = -1 },
        new() { X = 728, Y = 212, R = 36, S = 1.15f, Dir = 1 },
        new() { X = 878, Y = 224, R = 31, S = 1.10f, Dir = -1 },
        new() { X = 140, Y = 216, R = 39, S = 1.20f, Dir = 1 },
        new() { X = 248, Y = 180, R = 26, S = 1.00f, Dir = -1 },
        new() { X = 800, Y = 170, R = 27, S = 1.00f, Dir = 1 },
        new() { X = 60, Y = 183, R = 24, S = 1.00f, Dir = -1 },
        new() { X = 960, Y = 150, R = 23, S = 0.95f, Dir = 1 },
    };

    // ------------------------------------------------------------- plane state
    private float _px = 0, _py = 18f, _pz = 0;
    private float _yaw, _pitch, _roll, _yawRate, _pitchCmd, _speed = 27f;
    private float _camYaw, _camPitch, _camRoll, _camDist = 12.6f, _camHeight = 2.6f;
    private float _fovF = 252f, _horizonY;
    private float _camX, _camY, _camZ;
    private float _crx, _cux, _cuy, _cuz, _cfx, _cfy, _cfz;
    private float _propPhase;
    private float _manualBlend; // 0 auto .. 1 manual
    private bool _autoBoost;
    private float _boostAmount;
    private float _muzzleFlash;
    private float _scoreFlash;
    private int _score;
    private int _bestScore;
    private bool _wasManual;
    private float _lastBoostTime;
    private float _screenShake;

    // -------------------------------------------------------------- user input
    private bool _hasPointer;
    private float _mx = 0.5f, _my = 0.5f; // normalised 0..1 screen position
    private bool _leftDown, _rightDown;
    private long _lastActivityMs;

    public GameAudio? Audio { get; set; }
    public float Speed => _speed;
    public float BoostAmount => _boostAmount;
    public bool IsManualMode { get; private set; }
    public int Score => _score;

    // --------------------------------------------------------- entities/buffers
    private sealed class Enemy
    {
        public float X, Y, Z, Vx, Vy, Vz, Phase, Timer, Scale;
        public int Hp;
        public bool Alive;
        public float HitFlash;
    }
    private struct Bullet { public float X, Y, Z, Px, Py, Pz, Vx, Vy, Vz, Life; }
    private struct Spark { public float X, Y, Z, Vx, Vy, Vz, Life, MaxLife; public ushort Color; public byte Size; }
    private struct TrailPt { public float X, Y, Z; }
    private struct PFace { public int N; public fixed float X[4]; public fixed float Y[4]; public fixed float Z[4]; public ushort Color; public byte Outline; public float Depth; }

    private readonly Enemy[] _enemies = new Enemy[6];
    private readonly Bullet[] _bullets = new Bullet[40];
    private readonly Spark[] _sparks = new Spark[96];
    private int _sparkCount;
    private readonly TrailPt[] _trailL = new TrailPt[22];
    private readonly TrailPt[] _trailR = new TrailPt[22];
    private int _trailCountL, _trailCountR;
    private float _trailTimer;
    private float _spawnTimer = 0.8f;
    private float _fireCooldown;
    private int _targetIndex = -1;
    private uint _rngState = 0x13579BDFu;
    private float _predictAimYaw, _predictAimPitch;
    private float _autoTurnBias;
    private float _autoTurnTimer;
    private float _targetAlt = 18f;

    // ------------------------------------------------------- terrain scratch
    private const int NearR = 10, FarR = 6;
    private const float NearCS = 18f, FarCS = 64f;
    private const int NearV = 2 * NearR + 2, FarV = 2 * FarR + 2;
    private const int MaxNearCells = (2 * NearR + 1) * (2 * NearR + 1);
    private const int MaxFarCells = (2 * FarR + 1) * (2 * FarR + 1);
    private readonly float[] _nearH = new float[NearV * NearV];
    private readonly float[] _farH = new float[FarV * FarV];
    private struct Cell { public int Ix, Iz; public float Dist, Height; public byte Prop; public uint Seed; }
    private readonly Cell[] _nearCells = new Cell[MaxNearCells];
    private readonly Cell[] _farCells = new Cell[MaxFarCells];
    private int _nearCount, _farCount;
    private readonly ushort[] _fields =
    {
        C(24, 50, 82), C(30, 72, 86), C(45, 83, 72), C(78, 82, 62),
        C(106, 88, 53), C(59, 59, 101), C(42, 65, 105), C(85, 69, 48),
    };
    private readonly ushort[] _fieldLights =
    {
        C(44, 82, 118), C(52, 106, 112), C(70, 114, 92), C(112, 108, 78),
        C(142, 112, 62), C(82, 82, 130), C(66, 94, 138), C(116, 92, 62),
    };

    // ================================================================ startup
    public void Attach(lv_obj_t* root)
    {
        if (_attached) return;
        _attached = true;
        _loPin = GCHandle.Alloc(_loBuf, GCHandleType.Pinned);
        _fbPin = GCHandle.Alloc(_fbBuf, GCHandleType.Pinned);
        _lo = (ushort*)_loPin.AddrOfPinnedObject();
        _fb = (ushort*)_fbPin.AddrOfPinnedObject();
        for (int x = 0; x < LW; x++) _colU[x] = (x - LW * 0.5f) * 0.55f;

        for (int i = 0; i < _enemies.Length; i++) _enemies[i] = new Enemy();
        BuildPanorama();
        ResetWorld();

        _canvas = lv_canvas_create(root);
        lv_obj_set_pos(_canvas, 0, 0);
        lv_obj_set_size(_canvas, FW, FH);
        lv_canvas_set_buffer(_canvas, _fb, FW, FH, lv_color_format_t.LV_COLOR_FORMAT_RGB565);
        lv_obj_set_style_border_width(_canvas, 0, 0);
        lv_obj_set_style_pad_all(_canvas, 0, 0);
        lv_obj_set_style_radius(_canvas, 0, 0);
        lv_obj_set_style_bg_opa(_canvas, 0, 0);
        lv_obj_remove_flag(_canvas, lv_obj_flag_t.LV_OBJ_FLAG_CLICKABLE);
        lv_obj_move_to_index(_canvas, 0);
        // Draw one frame immediately so the canvas never shows uninitialised pixels.
        Render();
        lv_obj_invalidate(_canvas);
    }

    public void Detach()
    {
        if (!_attached) return;
        _attached = false;
        if (_loPin.IsAllocated) _loPin.Free();
        if (_fbPin.IsAllocated) _fbPin.Free();
    }

    private void ResetWorld()
    {
        _px = 120; _py = 19; _pz = -80;
        _yaw = 0.12f; _pitch = 0.03f; _roll = 0; _yawRate = 0; _speed = 27f;
        _camYaw = _yaw; _camPitch = 0.02f; _camRoll = 0;
        _time = 0; _score = 0; _bestScore = 0;
        _frameTime = 0; _muzzleFlash = 0; _screenShake = 0;
        _trailCountL = _trailCountR = 0; _trailTimer = 0;
        _spawnTimer = 0.6f; _targetIndex = -1; _autoBoost = false;
        IsManualMode = false; _wasManual = false; _manualBlend = 0;
        _lastActivityMs = -100000; _hasPointer = false;
        _rngState = 0x13579BDFu;
        for (int i = 0; i < _enemies.Length; i++) _enemies[i].Alive = false;
        _sparkCount = 0;
    }

    // ================================================================== input
    /// <summary>Called by the host with framebuffer coordinates whenever the pointer changes.</summary>
    public void NotifyPointerEvent(int fbX, int fbY, bool left, bool right, long nowMs)
    {
        _mx = Math.Clamp(fbX / (float)(FW - 1), 0f, 1f);
        _my = Math.Clamp(fbY / (float)(FH - 1), 0f, 1f);
        _leftDown = left; _rightDown = right;
        _hasPointer = true;
        _lastActivityMs = nowMs;
    }

    /// <summary>Host feeds the current button state every frame so holding a button keeps manual mode alive.</summary>
    public void SetButtons(bool left, bool right, long nowMs)
    {
        _leftDown = left; _rightDown = right;
        if (left || right) _lastActivityMs = nowMs;
    }

    /// <summary>Test/demo helper: feed normalised cursor and buttons with an explicit timestamp.</summary>
    public void SetPointerTest(float nx, float ny, bool left, bool right, long nowMs, bool bumpActivity = true)
    {
        _mx = Math.Clamp(nx, 0f, 1f); _my = Math.Clamp(ny, 0f, 1f);
        _leftDown = left; _rightDown = right; _hasPointer = true;
        if (bumpActivity) _lastActivityMs = nowMs;
    }

    public bool ShouldTick(long nowMs, int intervalMs = 40)
    {
        long due = (long)(_frameTime * 1000f);
        return _frameTime <= 0.0001f || due >= intervalMs;
    }

    // =============================================================== simulation
    public void Update(float dt, long nowMs)
    {
        if (dt <= 0) return;
        if (dt > 0.08f) dt = 0.08f;
        _time += dt; _frameTime += dt;

        bool manual = _hasPointer && ((nowMs - _lastActivityMs) < 3000 || _leftDown || _rightDown);
        IsManualMode = manual;
        _manualBlend += ((manual ? 1f : 0f) - _manualBlend) * Math.Min(1f, dt * 5f);
        _wasManual = manual;

        float forwardX = MathF.Sin(_yaw) * MathF.Cos(_pitch);
        float forwardY = MathF.Sin(_pitch);
        float forwardZ = MathF.Cos(_yaw) * MathF.Cos(_pitch);

        // ---- controls
        float yawRateCmd = 0f, pitchCmd = 0f;
        bool boost = false, fire = false;
        _predictAimYaw = _yaw; _predictAimPitch = _pitch;

        if (manual)
        {
            float nx = (_mx - 0.5f) * 2f;
            float ny = (_my - 0.5f) * 2f;
            float dz = 0.10f;
            if (MathF.Abs(nx) < dz) nx = 0f; else nx = MathF.Sign(nx) * (MathF.Abs(nx) - dz) / (1f - dz);
            float dzY = 0.08f;
            if (MathF.Abs(ny) < dzY) ny = 0f; else ny = MathF.Sign(ny) * (MathF.Abs(ny) - dzY) / (1f - dzY);
            yawRateCmd = nx * 1.75f;
            pitchCmd = -ny * 0.62f; // cursor above centre -> climb
            boost = _leftDown;
            fire = _rightDown;
        }
        else
        {
            UpdateAutoPilot(dt, out yawRateCmd, out pitchCmd, out boost, out fire);
        }

        // smooth handling, bank into turns
        _yawRate += (yawRateCmd - _yawRate) * Math.Min(1f, dt * 6.5f);
        yawRateCmd = _yawRate;
        if (manual)
        {
            _pitchCmd += (pitchCmd - _pitchCmd) * Math.Min(1f, dt * 6f);
        }
        else
        {
            _pitchCmd += (pitchCmd - _pitchCmd) * Math.Min(1f, dt * 3.6f);
        }
        _yaw += _yawRate * dt;
        _pitch += (_pitchCmd - _pitch) * Math.Min(1f, dt * 5.5f);
        _pitch = Math.Clamp(_pitch, -0.42f, 0.42f);
        float rollTarget = Math.Clamp(_yawRate * 0.86f, -0.72f, 0.72f);
        _roll += (rollTarget - _roll) * Math.Min(1f, dt * 5f);

        // speed & boost
        float baseSpeed = 27f;
        float targetSpeed = boost ? 45f : baseSpeed;
        float accel = boost ? 26f : 7f;
        _speed += Math.Clamp(targetSpeed - _speed, -accel * dt, accel * dt);
        _boostAmount += ((boost ? 1f : 0f) - _boostAmount) * Math.Min(1f, dt * 6f);
        if (boost) _lastBoostTime = _time;

        // integrate position
        forwardX = MathF.Sin(_yaw) * MathF.Cos(_pitch);
        forwardY = MathF.Sin(_pitch);
        forwardZ = MathF.Cos(_yaw) * MathF.Cos(_pitch);
        _px += forwardX * _speed * dt;
        _py += forwardY * _speed * dt;
        _pz += forwardZ * _speed * dt;

        // soft altitude envelope so neither autopilot nor a curious player can leave the pretty layer
        float minAlt = 11.5f;
        if (_py < minAlt)
        {
            _py += (minAlt - _py) * Math.Min(1f, dt * 6f);
            if (_pitchCmd < 0.05f) _pitchCmd += (0.08f - _pitchCmd) * Math.Min(1f, dt * 4f);
        }
        if (_py > 52f)
        {
            _py += (52f - _py) * Math.Min(1f, dt * 3f);
            if (_pitchCmd > -0.04f) _pitchCmd += (-0.06f - _pitchCmd) * Math.Min(1f, dt * 3f);
        }

        // camera lag gives the little plane a lively 3D attitude in frame
        _camYaw += (_yaw - _camYaw) * Math.Min(1f, dt * 4.2f);
        _camPitch += ((_pitch * 0.72f + 0.015f) - _camPitch) * Math.Min(1f, dt * 4f);
        _camRoll += (-_roll * 0.30f - _camRoll) * Math.Min(1f, dt * 4f);

        // ---- weapons
        _fireCooldown -= dt;
        _muzzleFlash = MathF.Max(0f, _muzzleFlash - dt);
        if (fire && _fireCooldown <= 0f)
        {
            FireBullet();
            _fireCooldown = 0.115f;
            _muzzleFlash = 0.07f;
        }

        UpdateEnemies(dt);
        UpdateBullets(dt);
        UpdateSparks(dt);

        // wingtip trails
        _trailTimer += dt;
        if (_trailTimer > 0.035f)
        {
            _trailTimer = 0;
            var tipL = PlanePoint(-3.55f, -0.05f, 0f);
            var tipR = PlanePoint(3.55f, -0.05f, 0f);
            PushTrail(_trailL, ref _trailCountL, tipL);
            PushTrail(_trailR, ref _trailCountR, tipR);
        }

        _propPhase += dt * (11f + _speed * 0.9f);
        _screenShake = MathF.Max(0f, _screenShake - dt * 3.5f);
        _scoreFlash = MathF.Max(0f, _scoreFlash - dt * 2.5f);
        FrameCount++;
    }

    private void UpdateAutoPilot(float dt, out float yawRateCmd, out float pitchCmd, out bool boost, out bool fire)
    {
        // Pick the most interesting raven ahead / nearby.
        int best = -1; float bestScore = float.MaxValue;
        float fwdX = MathF.Sin(_yaw) * MathF.Cos(_pitch);
        float fwdZ = MathF.Cos(_yaw) * MathF.Cos(_pitch);
        for (int i = 0; i < _enemies.Length; i++)
        {
            var e = _enemies[i];
            if (!e.Alive) continue;
            float dx = e.X - _px, dz = e.Z - _pz, dy = e.Y - _py;
            float dist = MathF.Sqrt(dx * dx + dz * dz + dy * dy);
            if (dist > 145f) continue;
            float dot = (dx * fwdX + dz * fwdZ) / MathF.Max(1e-3f, MathF.Sqrt(dx * dx + dz * dz));
            if (dot < -0.35f && dist > 40f) continue;
            float s = dist * (1.15f - dot * 0.35f);
            if (s < bestScore) { bestScore = s; best = i; }
        }
        _targetIndex = best;
        fire = false; boost = false;

        if (best >= 0)
        {
            var e = _enemies[best];
            float dx = e.X - _px, dz = e.Z - _pz, dy = e.Y - _py;
            float distXZ = MathF.Sqrt(dx * dx + dz * dz);
            // simple lead so tracers meet the moving raven
            float bulletSpeed = 138f;
            float tLead = Math.Clamp(distXZ / bulletSpeed, 0f, 1.2f);
            dx += e.Vx * tLead; dz += e.Vz * tLead; dy += e.Vy * tLead;
            float wantYaw = MathF.Atan2(dx, dz);
            float wantPitch = MathF.Atan2(dy, MathF.Sqrt(dx * dx + dz * dz));
            float yawErr = WrapAngle(wantYaw - _yaw);
            yawRateCmd = Math.Clamp(yawErr * 2.6f, -1.55f, 1.55f);
            pitchCmd = Math.Clamp(wantPitch, -0.30f, 0.34f);
            _targetAlt += (e.Y - _targetAlt) * Math.Min(1f, dt * 0.8f);
            if (MathF.Abs(yawErr) < 0.20f && distXZ < 115f)
            {
                fire = MathF.Abs(WrapAngle(_yaw - wantYaw)) < 0.11f && MathF.Abs(_pitch - wantPitch) < 0.14f;
                if (!fire) fire = (_time * 7f % 1f) < 0.12f; // occasional speculative burst shows cannon fire
            }
            boost = distXZ > 70f || MathF.Abs(yawErr) > 0.65f;
            _autoBoost = boost;
            return;
        }

        // Scenic cruise: lazy figure-eight wander, gentle climbs and dives, periodic boost bursts.
        _autoTurnTimer -= dt;
        if (_autoTurnTimer <= 0f)
        {
            _autoTurnTimer = 3.2f + Rnd() * 2.8f;
            _autoTurnBias = (Rnd() * 2f - 1f) * 0.48f;
            _targetAlt = 15f + Rnd() * 12f;
        }
        yawRateCmd = _autoTurnBias + 0.36f * MathF.Sin(_time * 0.27f) + 0.22f * MathF.Sin(_time * 0.53f + 1.7f);
        float aheadH = TerrainHeight(_px + fwdX * 55f, _pz + fwdZ * 55f);
        float safeAlt = MathF.Max(_targetAlt, aheadH + 10f);
        pitchCmd = Math.Clamp((safeAlt - _py) * 0.055f + 0.07f * MathF.Sin(_time * 0.21f + 0.8f), -0.22f, 0.30f);
        boost = MathF.Sin(_time * 0.42f + 0.3f) > 0.83f;
        _targetIndex = -1;
    }

    private static float WrapAngle(float a)
    {
        while (a > MathF.PI) a -= MathF.PI * 2f;
        while (a < -MathF.PI) a += MathF.PI * 2f;
        return a;
    }

    private void FireBullet()
    {
        int slot = -1;
        for (int i = 0; i < _bullets.Length; i++) if (_bullets[i].Life <= 0f) { slot = i; break; }
        if (slot < 0) slot = 0;
        var nose = PlanePoint(0f, 0.05f, 3.6f);
        float spreadX = (Rnd() - 0.5f) * 0.012f;
        float spreadY = (Rnd() - 0.5f) * 0.012f;
        float cy = _yaw + spreadX, cp = _pitch + spreadY;
        float dx = MathF.Sin(cy) * MathF.Cos(cp), dy = MathF.Sin(cp), dz = MathF.Cos(cy) * MathF.Cos(cp);
        float v = 142f;
        Audio?.Fire();
        _bullets[slot] = new Bullet
        {
            X = nose.X, Y = nose.Y, Z = nose.Z, Px = nose.X, Py = nose.Y, Pz = nose.Z,
            Vx = dx * v + MathF.Sin(_yaw) * _speed * 0.35f, Vy = dy * v, Vz = dz * v + MathF.Cos(_yaw) * _speed * 0.35f,
            Life = 1.15f
        };
    }

    private void UpdateBullets(float dt)
    {
        for (int i = 0; i < _bullets.Length; i++)
        {
            ref var b = ref _bullets[i];
            if (b.Life <= 0f) continue;
            b.Px = b.X; b.Py = b.Y; b.Pz = b.Z;
            b.X += b.Vx * dt; b.Y += b.Vy * dt; b.Z += b.Vz * dt;
            b.Life -= dt;
            if (b.Life <= 0f) continue;
            for (int j = 0; j < _enemies.Length; j++)
            {
                var e = _enemies[j];
                if (!e.Alive) continue;
                float dx = b.X - e.X, dy = b.Y - e.Y, dz = b.Z - e.Z;
                float rad = 3.4f * e.Scale;
                if (dx * dx + dy * dy + dz * dz < rad * rad)
                {
                    e.Hp--; e.HitFlash = 0.16f;
                    SpawnBurst(e.X, e.Y, e.Z, e.Hp <= 0 ? 22 : 5, e.Hp <= 0);
                    b.Life = 0f;
                    if (e.Hp <= 0)
                    {
                        e.Alive = false; _score++; _scoreFlash = 0.5f; _screenShake = MathF.Max(_screenShake, 0.35f);
                        Audio?.Explosion(); Audio?.Score();
                        if (_score > _bestScore) _bestScore = _score;
                        if (_targetIndex == j) _targetIndex = -1;
                    }
                    break;
                }
            }
        }
    }

    private void UpdateEnemies(float dt)
    {
        int alive = 0;
        for (int i = 0; i < _enemies.Length; i++)
        {
            var e = _enemies[i];
            if (!e.Alive) continue;
            alive++;
            e.HitFlash = MathF.Max(0f, e.HitFlash - dt);
            e.X += e.Vx * dt; e.Y += e.Vy * dt; e.Z += e.Vz * dt;
            e.Timer += dt;
            // gentle weaving orbit so ravens are lively targets
            e.Vy += MathF.Sin(e.Phase + e.Timer * 1.7f) * 2.2f * dt;
            e.Vx += MathF.Cos(e.Phase + e.Timer * 0.9f) * 1.4f * dt;
            e.Vz += MathF.Sin(e.Phase * 0.7f + e.Timer * 0.8f) * 1.4f * dt;
            e.Y = Math.Clamp(e.Y, 8f, 40f);
            float dx = e.X - _px, dz = e.Z - _pz;
            float d2 = dx * dx + dz * dz;
            if (d2 > 260f * 260f || e.Timer > 22f)
            {
                // recycle enemies that fall far behind into a new raven ahead
                SpawnEnemy(e);
            }
        }
        _spawnTimer -= dt;
        if (alive < 3 && _spawnTimer <= 0f)
        {
            for (int i = 0; i < _enemies.Length; i++)
            {
                if (!_enemies[i].Alive) { SpawnEnemy(_enemies[i]); break; }
            }
            _spawnTimer = 1.7f + Rnd() * 1.4f;
        }
    }

    private void SpawnEnemy(Enemy e)
    {
        float ang = _yaw + (Rnd() - 0.5f) * 1.25f;
        float dist = 62f + Rnd() * 46f;
        e.X = _px + MathF.Sin(ang) * dist;
        e.Z = _pz + MathF.Cos(ang) * dist;
        e.Y = Math.Clamp(_py + (Rnd() - 0.45f) * 18f, 11f, 36f);
        float cross = (Rnd() < 0.5f ? -1f : 1f) * (5f + Rnd() * 5f);
        float toward = -dist * 0.035f;
        float dirX = MathF.Cos(_yaw) * cross + MathF.Sin(_yaw) * toward;
        float dirZ = -MathF.Sin(_yaw) * cross + MathF.Cos(_yaw) * toward;
        e.Vx = dirX; e.Vz = dirZ; e.Vy = (Rnd() - 0.5f) * 3f;
        e.Phase = Rnd() * 6.283f; e.Timer = 0f; e.Hp = 2; e.Alive = true; e.HitFlash = 0f;
        e.Scale = 0.9f + Rnd() * 0.35f;
    }

    private void SpawnBurst(float x, float y, float z, int count, bool big)
    {
        for (int i = 0; i < count && _sparkCount < _sparks.Length; i++)
        {
            float a = Rnd() * 6.283f, b = Rnd() * 3.1416f;
            float sp = (big ? 14f : 8f) * (0.4f + Rnd());
            _sparks[_sparkCount++] = new Spark
            {
                X = x, Y = y, Z = z,
                Vx = MathF.Cos(a) * MathF.Sin(b) * sp, Vy = MathF.Cos(b) * sp * 0.8f + 3f, Vz = MathF.Sin(a) * MathF.Sin(b) * sp,
                Life = (big ? 0.95f : 0.5f) * (0.6f + Rnd() * 0.7f), MaxLife = 1f,
                Color = PickSparkColor(big), Size = (byte)(big ? 1 + (Rnd() < 0.55f ? 1 : 0) : 1)
            };
        }
    }

    private ushort PickSparkColor(bool big)
    {
        float r = Rnd();
        if (r < 0.34f) return ColCream;
        if (r < 0.68f) return ColGold;
        if (r < 0.88f) return ColOrange;
        return big ? C(255, 118, 140) : C(150, 220, 255);
    }

    private void UpdateSparks(float dt)
    {
        int w = 0;
        for (int i = 0; i < _sparkCount; i++)
        {
            var s = _sparks[i];
            s.Life -= dt;
            if (s.Life <= 0f) continue;
            s.Vy -= 7.5f * dt;
            s.Vx *= (1f - dt * 0.8f); s.Vz *= (1f - dt * 0.8f);
            s.X += s.Vx * dt; s.Y += s.Vy * dt; s.Z += s.Vz * dt;
            _sparks[w++] = s;
        }
        _sparkCount = w;
    }

    private static void PushTrail(TrailPt[] arr, ref int count, V3 p)
    {
        if (count < arr.Length)
        {
            arr[count++] = new TrailPt { X = p.X, Y = p.Y, Z = p.Z };
        }
        else
        {
            Array.Copy(arr, 1, arr, 0, arr.Length - 1);
            arr[arr.Length - 1] = new TrailPt { X = p.X, Y = p.Y, Z = p.Z };
        }
    }

    private float Rnd()
    {
        // xorshift32 -> [0,1)
        uint x = _rngState;
        x ^= x << 13; x ^= x >> 17; x ^= x << 5;
        _rngState = x;
        return (x & 0xFFFFFF) / 16777216f;
    }

    // ================================================================ rendering
    public void Render()
    {
        long t0 = Environment.TickCount64;
        if (!_attached) return;

        SetupCamera();
        DrawSky();
        DrawMountains();
        BuildTerrainCells();
        DrawCells();
        DrawTrails();
        DrawEnemies();
        DrawBullets();
        DrawPlane();
        DrawSparks();
        DrawSpeedLines();
        DrawHud();
        ExpandToCanvas();
        LastRenderMs = Environment.TickCount64 - t0;
    }

    private void SetupCamera()
    {
        _horizonY = LH * 0.49f + _camPitch * 44f;
        _fovF = 252f;
        float shakeX = (_screenShake > 0 ? MathF.Sin(_time * 73f) * _screenShake * 2.2f : 0);
        float shakeY = (_screenShake > 0 ? MathF.Cos(_time * 61f) * _screenShake * 2.2f : 0);
        _screenShakeX = shakeX; _screenShakeY = shakeY;

        float cy = _camYaw, cp = _camPitch;
        float cyaw = MathF.Cos(cy), syaw = MathF.Sin(cy);
        float cpit = MathF.Cos(cp), spit = MathF.Sin(cp);
        // camera basis (pitch contributes a soft horizon shift instead of a full rotation so the chase view stays steady)
        _cfx = MathF.Sin(cyaw) * cpit; _cfy = spit; _cfz = MathF.Cos(cyaw) * cpit;
        _crx = cyaw; _cux = -syaw * spit; _cuy = cpit; _cuz = -cyaw * spit;
        _crx = MathF.Cos(cy); // right = (cos yaw, 0, -sin yaw)
        _crx = cyaw; _cux = -syaw * spit; _cuy = cpit; _cuz = -cyaw * spit;
        // recompute rigorously: right=(cos,0,-sin); up=cross(dir,right)=(-sin*sinp, cosp, -cos*sinp)
        float rightX = cyaw, rightZ = -syaw;
        float upX = -syaw * spit, upY = cpit, upZ = -cyaw * spit;
        _crx = rightX; _cux = upX; _cuy = upY; _cuz = upZ;
        _cfx = syaw * cpit; _cfy = spit; _cfz = cyaw * cpit;

        float back = _camDist + _camRoll * 1.2f;
        _camX = _px - MathF.Sin(_camYaw) * back;
        _camZ = _pz - MathF.Cos(_camYaw) * back;
        _camY = _py + _camHeight - _camPitch * 1.0f;
        // keep the camera above the local hills so the view never dips under terrain
        float ground = TerrainHeight(_camX, _camZ) + 2.4f;
        if (_camY < ground) _camY = ground;
    }
    private float _screenShakeX, _screenShakeY;

    private struct V3 { public float X, Y, Z; }
    private V3 CamTransform(float wx, float wy, float wz)
    {
        float dx = wx - _camX, dy = wy - _camY, dz = wz - _camZ;
        return new V3
        {
            X = dx * _crx + dz * (-MathF.Sin(_camYaw)),
            Y = dx * _cux + dy * _cuy + dz * _cuz,
            Z = dx * _cfx + dy * _cfy + dz * _cfz
        };
    }

    // ------------------------------------------------------------------- sky
    private void DrawSky()
    {
        baseU = (int)MathF.Round((_camYaw / (MathF.PI * 2f)) * PW + 560f - (LW * 0.5f) * 0.55f);
        int baseI = ((baseU % PW) + PW) % PW;
        float hY = _horizonY;
        ushort* dst = _lo;
        fixed (ushort* pp = _pano)
        {
            int lastSkyRow = (int)MathF.Floor(hY) + 1;
            if (lastSkyRow > LH) lastSkyRow = LH;
            for (int y = 0; y < lastSkyRow; y++)
            {
                int v = 255 - (int)((hY - y) * 0.65f);
                if (v > 255) v = 255;
                ushort* row = pp + (v < 0 ? 0 : v) * PW;
                ushort* outRow = dst + y * LW;
                for (int x = 0; x < LW; x++)
                {
                    int u = (baseI + (int)_colU[x]) & PMASK;
                    outRow[x] = row[u];
                }
            }
            for (int y = lastSkyRow; y < LH; y++)
            {
                ushort* outRow = dst + y * LW;
                for (int x = 0; x < LW; x++) outRow[x] = ColHorizonFog;
            }
        }
        // twinkling stars are anchored to the panorama's azimuth/elevation
        for (int i = 0; i < _skyStars.Length; i++)
        {
            var s = _skyStars[i];
            float du = s.U - baseU;
            if (du < -PW * 0.5f) du += PW; else if (du > PW * 0.5f) du -= PW;
            float sx = LW * 0.5f + du / 0.55f;
            float sy = hY - (255f - s.V) / 0.65f;
            if (sx < 2 || sx > LW - 3 || sy < 3 || sy > hY + 1) continue;
            float tw = 0.5f + 0.5f * MathF.Sin(_time * (2.2f + s.Phase * 0.35f) + s.Phase);
            if (tw < 0.48f) continue;
            int ix = (int)sx, iy = (int)sy;
            ushort c = tw > 0.82f ? C(255, 250, 222) : ColCream;
            PutPx(ix, iy, c);
            if (tw > 0.70f)
            {
                PutPx(ix - 1, iy, c); PutPx(ix + 1, iy, c); PutPx(ix, iy - 1, c); PutPx(ix, iy + 1, c);
                if (tw > 0.9f) { PutPx(ix - 2, iy, ColGold); PutPx(ix + 2, iy, ColGold); PutPx(ix, iy - 2, ColGold); PutPx(ix, iy + 2, ColGold); }
            }
        }
    }
    private int baseU;

    private void BuildPanorama()
    {
        var rng = new Random(20261231);
        // 1) vertical gradient with wavy, paint-like strata
        for (int y = 0; y < PH; y++)
        {
            float t = y / (float)(PH - 1);
            for (int x = 0; x < PW; x++)
            {
                float wave = 0.5f + 0.5f * MathF.Sin(x * 0.018f + MathF.Sin(y * 0.045f) * 1.4f + y * 0.063f);
                float t2 = Math.Clamp(t + (wave - 0.5f) * 0.055f, 0f, 1f);
                float r, g, b;
                if (t2 < 0.58f)
                {
                    float k = t2 / 0.58f;
                    r = 6 + 11 * k; g = 18 + 27 * k; b = 48 + 58 * k;
                }
                else
                {
                    float k = (t2 - 0.58f) / 0.42f;
                    r = 17 + 22 * k; g = 45 + 45 * k; b = 106 + 46 * k;
                }
                int jitter = (int)((rng.NextDouble() - 0.5) * 4.5);
                _pano[y * PW + x] = Clamp565(C((int)r + jitter, (int)g + jitter, (int)b + jitter));
            }
        }
        // 2) broad under-painting dabs
        for (int i = 0; i < 620; i++)
        {
            float x = (float)(rng.NextDouble() * PW), y = 70 + (float)rng.NextDouble() * 183;
            float a = FlowAngle(x, y);
            ushort col = BluePick(rng, x, y, 0.35f);
            BrushStroke(x, y, a, 8f + (float)rng.NextDouble() * 10f, 2.4f + (float)rng.NextDouble() * 2.2f, col, 6);
        }
        // 3) explicit spiral arms around vortices - the signature Starry Night swirls
        foreach (var v in Vortices)
        {
            int arms = 13 + (int)(v.R * 0.11f);
            for (int arm = 0; arm < arms; arm++)
            {
                float theta0 = arm * (MathF.PI * 2f / arms) + (float)rng.NextDouble() * 0.25f;
                float r0 = v.R * (0.10f + (float)rng.NextDouble() * 0.20f);
                float r1 = v.R * (0.95f + (float)rng.NextDouble() * 0.45f);
                float span = (float)(1.7 + rng.NextDouble() * 2.4) * v.Dir;
                float x = v.X + MathF.Cos(theta0) * r0;
                float y = v.Y + MathF.Sin(theta0) * r0 * 0.72f;
                int steps = 10 + (int)(r1 * 0.16f);
                bool warm = (arm % 5 == 2) || (arm % 7 == 3);
                float lum = 0.15f + (arm % 4) * 0.14f;
                for (int s = 0; s < steps; s++)
                {
                    float k = s / (float)(steps - 1);
                    float rr = r0 + (r1 - r0) * k;
                    float ang = theta0 + span * k * 1.55f;
                    x = v.X + MathF.Cos(ang) * rr;
                    y = v.Y + MathF.Sin(ang) * rr * 0.72f;
                    ushort col;
                    if (warm && k > 0.28f)
                        col = k > 0.62f ? C(255, 228, 132) : C(244, 183, 72);
                    else
                        col = PickSwirlBlue(rng, lum, k);
                    float thick = 1.15f + k * 1.25f;
                    DrawDab(x, y, thick, col);
                    if (warm && k > 0.45f) { DrawDab(x + 1, y - 1, thick * 0.65f, C(255, 245, 195)); }
                }
            }
            // dark troughs emphasise the vortex
            for (int arm = 0; arm < 5; arm++)
            {
                float theta0 = arm * 1.2566f + 0.35f;
                for (int s = 0; s < 9; s++)
                {
                    float rr = v.R * (0.22f + s * 0.095f);
                    float ang = theta0 + s * 0.42f * v.Dir;
                    DrawDab(v.X + MathF.Cos(ang) * rr, v.Y + MathF.Sin(ang) * rr * 0.72f, 2.6f, C(9, 27, 74));
                }
            }
        }
        // 4) flowing strokes everywhere
        for (int pass = 0; pass < 3; pass++)
        {
            int n = pass == 0 ? 1100 : pass == 1 ? 760 : 240;
            for (int i = 0; i < n; i++)
            {
                float x = (float)(rng.NextDouble() * PW);
                float y = 88 + (float)rng.NextDouble() * 167;
                float a = FlowAngle(x, y);
                ushort col;
                if (pass == 0) col = BluePick(rng, x, y, 0.12f);
                else if (pass == 1) col = BluePick(rng, x, y, 0.40f);
                else col = rng.NextDouble() < 0.55 ? C(255, 213, 108) : (rng.NextDouble() < 0.5 ? C(127, 208, 233) : C(244, 173, 74));
                float len = pass == 2 ? 4.5f + (float)rng.NextDouble() * 5 : 7 + (float)rng.NextDouble() * 10;
                float thick = pass == 2 ? 1.3f + (float)rng.NextDouble() * 1.1f : 1.4f + (float)rng.NextDouble() * 1.8f;
                BrushStroke(x, y, a, len, thick, col, 8);
                // impasto highlight: a lighter thin line along one side of the stroke
                if (rng.NextDouble() < 0.55)
                {
                    ushort hi = Lighten(col, pass == 2 ? 0.35f : 0.28f);
                    BrushStroke(x, y - 1.0f, a, len * 0.65f, MathF.Max(0.8f, thick * 0.45f), hi, 5);
                }
            }
        }
        // 5) horizon glow strokes
        for (int i = 0; i < 260; i++)
        {
            float x = (float)(rng.NextDouble() * PW), y = 242f + (float)rng.NextDouble() * 13f;
            float r = (float)rng.NextDouble();
            ushort col = r < 0.40 ? C(99, 178, 213) : r < 0.72 ? C(158, 213, 224) : C(243, 195, 104);
            float len = 10 + (float)rng.NextDouble() * 18;
            BrushStroke(x, y, 0.08f * MathF.Sin(x * 0.02f), len, 1.4f + (float)rng.NextDouble() * 1.6f, col, 9);
        }
        // 6) glowing stars and the crescent moon
        foreach (var s in _skyStars) PaintStar(s.U, s.V, s.R, rng);
        PaintMoon(642, 194, 15.5f, rng);
    }

    private static ushort PickSwirlBlue(Random rng, float lum, float k)
    {
        float r = (float)rng.NextDouble();
        if (k > 0.5f && r > 0.62f) return r > 0.82f ? C(176, 228, 238) : C(92, 177, 221);
        if (r > 0.52f) return C(62, 132, 204);
        return C(27, 73, 148);
    }

    private float FlowAngle(float x, float y)
    {
        // gentle laminar wave + vortices (tangent direction, elliptical for the 1024x256 strip)
        float fx = MathF.Cos(x * 0.011f + y * 0.05f) + 0.6f * MathF.Cos(x * 0.027f - y * 0.036f + 1.3f);
        float fy = 0.35f * MathF.Sin(x * 0.016f + y * 0.03f) + 0.25f * MathF.Sin(x * 0.031f - y * 0.02f);
        float sx = fx, sy = fy;
        foreach (var v in Vortices)
        {
            float dx = x - v.X, dy = y - v.Y;
            if (dx > 512) dx -= PW; else if (dx < -512) dx += PW;
            float ry = dy / 0.72f;
            float rr = dx * dx + ry * ry;
            float r2 = v.R * v.R;
            if (rr > r2 * 7.5f) continue;
            float w = MathF.Exp(-rr / (r2 * 2.6f)) * 4.2f * v.S;
            float l = MathF.Sqrt(rr) + 0.001f;
            // tangent = (-dy, dx)/l, scaled back to ellipse space
            sx += (-dy / l) * w * v.Dir;
            sy += (dx / l) * 0.72f * w * v.Dir;
        }
        return MathF.Atan2(sy, sx);
    }

    private ushort BluePick(Random rng, float x, float y, float brightness)
    {
        // brighter picks near vortices / along bright wave bands
        float boost = brightness;
        foreach (var v in Vortices)
        {
            float dx = x - v.X, dy = (y - v.Y) / 0.72f;
            float rr = dx * dx + dy * dy;
            boost += MathF.Exp(-rr / (v.R * v.R * 2.0f)) * 0.45f;
        }
        boost += 0.18f * MathF.Sin(x * 0.031f + y * 0.055f);
        double r = rng.NextDouble();
        if (boost > 0.62f)
        {
            if (r < 0.18) return C(172, 228, 240);
            if (r < 0.58) return C(81, 167, 222);
            if (r < 0.88) return C(42, 109, 186);
            return C(26, 72, 148);
        }
        if (boost > 0.34f)
        {
            if (r < 0.08) return C(118, 201, 233);
            if (r < 0.45) return C(48, 118, 190);
            if (r < 0.86) return C(30, 82, 158);
            return C(20, 56, 124);
        }
        if (r < 0.28) return C(21, 61, 135);
        if (r < 0.70) return C(15, 43, 106);
        return C(10, 30, 84);
    }

    private void BrushStroke(float x, float y, float angle, float length, float thick, ushort color, int curveWrap)
    {
        float step = 1.6f;
        int n = Math.Max(2, (int)(length / step));
        for (int i = 0; i <= n; i++)
        {
            float k = i / (float)n;
            float px = x + MathF.Cos(angle) * length * k;
            float py = y + MathF.Sin(angle) * length * k + MathF.Sin(k * 3.1f + x * 0.07f) * 1.0f;
            angle += 0.05f * MathF.Sin(x * 0.03f + y * 0.04f + k * 3f);
            DrawDab(px, py, thick * (0.72f + 0.35f * MathF.Sin(k * MathF.PI)), color);
            if (curveWrap <= 0) break;
        }
        // emulate a loaded brush: slightly rounder, brighter dab at the middle
        DrawDab(x + MathF.Cos(angle) * length * 0.55f, y + MathF.Sin(angle) * length * 0.55f, thick * 0.55f, Lighten(color, 0.22f));
    }

    private void DrawDab(float x, float y, float radius, ushort color)
    {
        int r = (int)MathF.Ceiling(radius);
        if (r < 1) r = 1;
        int cx = (int)MathF.Round(x), cy = (int)MathF.Round(y);
        for (int dy = -r; dy <= r; dy++)
        {
            int yy = cy + dy;
            if (yy < 0 || yy >= PH) continue;
            int span = (int)MathF.Sqrt(MathF.Max(0f, radius * radius - dy * dy));
            for (int dx = -span; dx <= span; dx++)
            {
                int xx = (cx + dx) & PMASK;
                _pano[yy * PW + xx] = color;
            }
        }
    }

    private void PaintStar(float u, float v, float r, Random rng)
    {
        // wide stippled halo: several broken rings of paint dabs
        for (int ring = 0; ring < 4; ring++)
        {
            float rr = r * (1.35f + ring * 0.62f) + (float)rng.NextDouble() * 1.5f;
            int dabs = 14 + ring * 5;
            for (int i = 0; i < dabs; i++)
            {
                if (ring > 0 && rng.NextDouble() < 0.25) continue;
                float a = (i / (float)dabs) * MathF.PI * 2f + (float)rng.NextDouble() * 0.2f;
                float x = u + MathF.Cos(a) * rr * 1.25f;
                float y = v + MathF.Sin(a) * rr * 0.80f;
                ushort col;
                if (ring == 0) col = i % 3 == 0 ? C(255, 240, 178) : C(252, 209, 91);
                else if (ring == 1) col = i % 2 == 0 ? C(245, 181, 73) : C(255, 225, 131);
                else if (ring == 2) col = i % 3 == 0 ? C(117, 200, 228) : C(214, 228, 201);
                else col = i % 2 == 0 ? C(80, 155, 213) : C(50, 111, 180);
                DrawDab(x, y, 1.2f + (float)rng.NextDouble() * 1.4f, col);
            }
        }
        // core
        DrawDab(u, v, r * 0.62f, C(255, 235, 150));
        DrawDab(u - 0.3f, v - 0.3f, r * 0.36f, C(255, 252, 226));
        // little cross flare
        DrawDab(u - r * 1.2f, v, 1.05f, C(255, 208, 96));
        DrawDab(u + r * 1.2f, v, 1.05f, C(255, 208, 96));
        DrawDab(u, v - r * 1.05f, 1.05f, C(255, 208, 96));
        DrawDab(u, v + r * 1.05f, 1.05f, C(255, 208, 96));
    }

    private void PaintMoon(float u, float v, float r, Random rng)
    {
        // big swirling nimbus
        for (int ring = 0; ring < 5; ring++)
        {
            float rr = r * (1.35f + ring * 0.44f);
            int dabs = 26 + ring * 6;
            for (int i = 0; i < dabs; i++)
            {
                float a = i * (MathF.PI * 2f / dabs) + ring * 0.31f;
                float x = u + MathF.Cos(a) * rr * 1.15f;
                float y = v + MathF.Sin(a) * rr * 0.82f;
                ushort col;
                if (ring <= 1) col = i % 3 == 0 ? C(255, 246, 198) : C(255, 210, 92);
                else if (ring == 2) col = i % 2 == 0 ? C(246, 166, 64) : C(255, 222, 122);
                else if (ring == 3) col = i % 3 == 0 ? C(130, 207, 231) : C(224, 226, 184);
                else col = i % 2 == 0 ? C(82, 157, 213) : C(49, 113, 183);
                DrawDab(x, y, 1.8f + (float)rng.NextDouble() * 1.8f, col);
            }
        }
        // golden disc
        DrawDab(u, v, r, C(255, 214, 98));
        DrawDab(u - 1.2f, v - 0.8f, r * 0.86f, C(255, 236, 152));
        DrawDab(u - 2.4f, v - 1.5f, r * 0.62f, C(255, 247, 201));
        // crescent cut-out: deep-blue sky swirl painted over the upper-left
        for (int dy = -(int)r; dy <= (int)r; dy++)
        {
            for (int dx = -(int)r; dx <= (int)r; dx++)
            {
                float ox = dx + r * 0.42f, oy = dy + r * 0.20f;
                if (ox * ox + oy * oy < r * r * 0.78f)
                {
                    float k = (dx + r) / (2 * r);
                    ushort col = k < 0.5f ? C(25, 68, 143) : C(18, 50, 118);
                    DrawDab(u + dx, v + dy, 0.9f, col);
                }
            }
        }
        // crescent bright rim + warm edge strokes
        for (int i = 0; i < 14; i++)
        {
            float a = -0.75f + i * 0.19f;
            DrawDab(u + MathF.Cos(a) * r * 0.86f, v + MathF.Sin(a) * r * 0.86f, 2.0f, i % 3 == 0 ? C(255, 250, 222) : C(255, 226, 128));
        }
        DrawDab(u - r * 0.9f, v - r * 0.5f, 2.2f, C(255, 188, 73));
    }

    // ------------------------------------------------------------- mountains
    private void DrawMountains()
    {
        // Paper-cut layers of moonlit peaks; the ridges are evaluated in world
        // coordinates around the camera so new silhouettes keep appearing forever.
        DrawMountainLayer(940f, 102f, 138f, C(35, 68, 122), C(97, 148, 198), 0.72f, 71);
        DrawMountainLayer(660f, 56f, 98f, C(19, 40, 86), C(68, 112, 168), 0.94f, 37);
    }

    private void DrawMountainLayer(float radius, float hBase, float hAmp, ushort color, ushort rim, float detail, int seed)
    {
        const int N = 96;
        float step = MathF.PI * 2f / N;
        float prevX = 0, prevY = 0; bool prevOk = false;
        float* xs = stackalloc float[4]; float* ys = stackalloc float[4];
        for (int i = 0; i <= N; i++)
        {
            float a = i * step + 0.13f;
            float wx = _camX + MathF.Sin(a) * radius;
            float wz = _camZ + MathF.Cos(a) * radius;
            float n = Fbm(wx * 0.0034f, wz * 0.0034f, 4, detail, seed);
            float ridge = 1f - MathF.Abs(Fbm(wx * 0.0064f - 3.1f, wz * 0.0064f + 8.2f, 3, detail, seed + 9) * 2f - 1f);
            float shape = Math.Clamp(0.18f + n * 0.78f + ridge * ridge * 0.42f, 0f, 1.35f);
            float h = hBase * 0.42f + hAmp * shape;
            var c = CamTransform(wx, h, wz);
            bool ok = c.Z > 4f;
            if (ok)
            {
                float sx = LW * 0.5f + c.X * _fovF / c.Z + _screenShakeX;
                float sy = _horizonY - c.Y * _fovF / c.Z + _screenShakeY;
                if (prevOk)
                {
                    float baseY = _horizonY + 44f;
                    // slightly lighter paint on higher ridge sections
                    float avgY = (prevY + sy) * 0.5f;
                    float high = Math.Clamp((_horizonY - 12f - avgY) / 42f, 0f, 1f);
                    ushort fill = Lighten(color, high * 0.16f);
                    xs[0] = prevX; ys[0] = prevY; xs[1] = sx; ys[1] = sy; xs[2] = sx; ys[2] = baseY; xs[3] = prevX; ys[3] = baseY;
                    FillScreenPoly(xs, ys, 4, fill);
                    // moonlit rim: a few pixels of thick paint right under the crest
                    DrawLine((int)prevX, (int)prevY, (int)sx, (int)sy, rim);
                    DrawLine((int)prevX, (int)prevY + 1, (int)sx, (int)sy + 1, Lerp565(fill, rim, 0.45f));
                    DrawLine((int)prevX, (int)prevY + 2, (int)sx, (int)sy + 2, Lerp565(fill, rim, 0.12f));
                }
                prevX = sx; prevY = sy; prevOk = true;
            }
            else
            {
                prevOk = false;
            }
        }
    }

    private static float Fbm(float x, float z, int oct, float detail, int seed)
    {
        float sum = 0, amp = 0.55f, norm = 0, fx = x, fz = z;
        for (int i = 0; i < oct; i++)
        {
            sum += ValueNoise(fx, fz, seed + i * 37) * amp;
            norm += amp; amp *= detail; fx *= 2.03f; fz *= 2.03f;
        }
        return sum / norm;
    }

    // --------------------------------------------------------------- terrain
    private float TerrainHeight(float x, float z)
    {
        float n = ValueNoise(x * 0.0085f + 17.3f, z * 0.0085f - 5.1f, 101);
        float n2 = ValueNoise(x * 0.024f - 9.2f, z * 0.024f + 12.7f, 211);
        float n3 = ValueNoise(x * 0.068f + 3.0f, z * 0.068f - 8.0f, 307);
        float hills = (n - 0.38f) * 12f + (n2 - 0.5f) * 4.2f + (n3 - 0.5f) * 1.2f;
        return Math.Clamp(2.2f + hills, 0.5f, 13.5f);
    }

    private float VillageNoise(float x, float z) =>
        ValueNoise(x * 0.0062f + 41.7f, z * 0.0062f - 23.3f, 409) * 0.72f +
        ValueNoise(x * 0.019f - 4.4f, z * 0.019f + 18.6f, 433) * 0.28f;

    private static uint Hash2(int x, int y, uint seed = 0)
    {
        uint h = (uint)x * 374761393u + (uint)y * 668265263u + seed * 1442695041u + 0x9E3779B9u;
        h = (h ^ (h >> 13)) * 1274126177u;
        h ^= h >> 16;
        h *= 2246822519u;
        h ^= h >> 13;
        return h;
    }

    private static float ValueNoise(float x, float z, int seed = 0)
    {
        int xi = (int)MathF.Floor(x), zi = (int)MathF.Floor(z);
        float fx = x - xi, fz = z - zi;
        fx = fx * fx * (3f - 2f * fx); fz = fz * fz * (3f - 2f * fz);
        float a = (Hash2(xi, zi, (uint)seed) & 0xFFFFFF) / 16777216f;
        float b = (Hash2(xi + 1, zi, (uint)seed) & 0xFFFFFF) / 16777216f;
        float c = (Hash2(xi, zi + 1, (uint)seed) & 0xFFFFFF) / 16777216f;
        float d = (Hash2(xi + 1, zi + 1, (uint)seed) & 0xFFFFFF) / 16777216f;
        float ab = a + (b - a) * fx, cd = c + (d - c) * fx;
        return ab + (cd - ab) * fz;
    }

    private static float Hash01(uint h) => (h & 0xFFFFFF) / 16777216f;

    private void BuildTerrainCells()
    {
        // --- near grid
        int ncx = (int)MathF.Floor(_camX / NearCS), ncz = (int)MathF.Floor(_camZ / NearCS);
        int nvx0 = ncx - NearR, nvz0 = ncz - NearR;
        for (int j = 0; j < NearV; j++)
        {
            float wz = (nvz0 + j) * NearCS;
            for (int i = 0; i < NearV; i++)
            {
                float wx = (nvx0 + i) * NearCS;
                _nearH[j * NearV + i] = TerrainHeight(wx, wz);
            }
        }
        _nearCount = 0;
        float yawSin = MathF.Sin(_camYaw), yawCos = MathF.Cos(_camYaw);
        for (int j = 0; j < 2 * NearR + 1; j++)
        {
            int iz = ncz - NearR + j;
            float cz = (iz + 0.5f) * NearCS;
            for (int i = 0; i < 2 * NearR + 1; i++)
            {
                int ix = ncx - NearR + i;
                float cx = (ix + 0.5f) * NearCS;
                float dx = cx - _camX, dz = cz - _camZ;
                float dist = MathF.Sqrt(dx * dx + dz * dz);
                // quick angular cull: skip cells well behind the camera
                if (dist > 36f && (dx * yawSin + dz * yawCos) / dist < -0.55f) continue;
                ref var c = ref _nearCells[_nearCount++];
                c.Ix = ix; c.Iz = iz; c.Dist = dist; c.Height = 0; c.Prop = 0; c.Seed = 0;
            }
        }
        Array.Sort(_nearCells, 0, _nearCount, CellComparer.Instance);

        // --- far grid
        int fcx = (int)MathF.Floor(_camX / FarCS), fcz = (int)MathF.Floor(_camZ / FarCS);
        int fvx0 = fcx - FarR, fvz0 = fcz - FarR;
        for (int j = 0; j < FarV; j++)
        {
            float wz = (fvz0 + j) * FarCS;
            for (int i = 0; i < FarV; i++)
            {
                float wx = (fvx0 + i) * FarCS;
                _farH[j * FarV + i] = TerrainHeight(wx, wz);
            }
        }
        _farCount = 0;
        for (int j = 0; j < 2 * FarR + 1; j++)
        {
            int iz = fcz - FarR + j;
            float cz = (iz + 0.5f) * FarCS;
            for (int i = 0; i < 2 * FarR + 1; i++)
            {
                int ix = fcx - FarR + i;
                float cx = (ix + 0.5f) * FarCS;
                float dx = cx - _camX, dz = cz - _camZ;
                float dist = MathF.Sqrt(dx * dx + dz * dz);
                if (dist > 505f) continue;
                if (dist > 75f && (dx * yawSin + dz * yawCos) / dist < -0.35f) continue;
                ref var c = ref _farCells[_farCount++];
                c.Ix = ix; c.Iz = iz; c.Dist = dist; c.Height = 0; c.Prop = 0; c.Seed = 0;
            }
        }
        Array.Sort(_farCells, 0, _farCount, CellComparer.Instance);
    }

    private sealed class CellComparer : IComparer<Cell>
    {
        public static readonly CellComparer Instance = new();
        public int Compare(Cell a, Cell b) => b.Dist.CompareTo(a.Dist); // far -> near
    }

    private void DrawCells()
    {
        DrawCellGrid(false);
        DrawCellGrid(true);
    }

    private void DrawCellGrid(bool near)
    {
        int count = near ? _nearCount : _farCount;
        Cell[] cells = near ? _nearCells : _farCells;
        float cs = near ? NearCS : FarCS;
        int vn = near ? NearV : FarV;
        float[] hs = near ? _nearH : _farH;
        int ncx = (int)MathF.Floor(_px / cs); // only used to derive vertex origin below
        int centerX = near ? (int)MathF.Floor(_camX / cs) - NearR : (int)MathF.Floor(_camX / cs) - FarR;
        int centerZ = near ? (int)MathF.Floor(_camZ / cs) - NearR : (int)MathF.Floor(_camZ / cs) - FarR;

        for (int ci = 0; ci < count; ci++)
        {
            ref var c = ref cells[ci];
            int vx = c.Ix - centerX, vz = c.Iz - centerZ;
            float h00 = hs[vz * vn + vx], h10 = hs[vz * vn + vx + 1];
            float h01 = hs[(vz + 1) * vn + vx], h11 = hs[(vz + 1) * vn + vx + 1];
            float x0 = c.Ix * cs, x1 = x0 + cs, z0 = c.Iz * cs, z1 = z0 + cs;
            float avgY = (h00 + h10 + h01 + h11) * 0.25f;

            // cull against the view before any pixel work
            float midX = (x0 + x1) * 0.5f - _camX, midZ = (z0 + z1) * 0.5f - _camZ;
            float dotFwd = midX * _cfx + midZ * _cfz;
            float radius = cs * 0.75f;
            if (dotFwd < -radius) continue;
            if (c.Dist > radius + 4f && dotFwd / c.Dist < -0.42f) continue;

            float wx = (x0 + x1) * 0.5f, wz = (z0 + z1) * 0.5f;
            float biome = Fbm(wx * 0.011f + 31.3f, wz * 0.011f - 17.7f, 2, 0.5f, 503);
            float patch = ValueNoise(wx * 0.034f + 5.5f, wz * 0.034f + 9.5f, 521);
            ref var nearCell = ref c;
            if (near)
            {
                nearCell.Seed = Hash2(c.Ix, c.Iz, 17);
                float village = VillageNoise(wx, wz);
                uint seed = nearCell.Seed;
                if (village > 0.60f && (seed % 31u) == 0u) nearCell.Prop = 3;      // church
                else if (village > 0.54f && (seed % 8u) == 0u) nearCell.Prop = 1;  // house
                else if (seed % 19u == 0u || (village > 0.48f && seed % 7u == 0u)) nearCell.Prop = 2; // cypress
                else if (seed % 173u == 0u) nearCell.Prop = 1;
                else nearCell.Prop = 0;
            }
            int fieldIdx = Math.Clamp((int)(patch * _fields.Length + biome * 2.5f) % _fields.Length, 0, _fields.Length - 1);
            ushort col = _fields[fieldIdx];
            // height shading: higher ridges catch the moonlight
            float shade = Math.Clamp((avgY - 2f) / 11f, 0f, 1f);
            if (shade > 0.5f) col = Lighten(col, (shade - 0.5f) * 0.38f);
            if (shade < 0.2f) col = Darken(col, (0.2f - shade) * 0.8f);
            // per-cell patchwork variation
            float vary = (Hash01(Hash2(c.Ix, c.Iz, 29)) - 0.5f) * 0.16f;
            col = vary >= 0 ? Lighten(col, vary) : Darken(col, -vary);
            // painterly furrows / fields: lighter strips follow alternating cells
            if (((c.Ix + c.Iz) & 3) == 0) col = Lighten(col, 0.06f);
            // distance fog to horizon
            float fogT = Math.Clamp((c.Dist - (near ? 55f : 110f)) / (near ? 250f : 360f), 0f, near ? 0.68f : 0.92f);
            col = Lerp565(col, ColHorizonFog, fogT * fogT * (3f - 2f * fogT) * 0.85f + fogT * 0.15f);

            bool drawn = DrawWorldQuad(
                new V3 { X = x0, Y = h00, Z = z0 }, new V3 { X = x1, Y = h10, Z = z0 },
                new V3 { X = x1, Y = h11, Z = z1 }, new V3 { X = x0, Y = h01, Z = z1 }, col, out float q0x, out float q0y, out float q1x, out float q1y, out float q2x, out float q2y, out float q3x, out float q3y, out bool fullyFront);
            if (!drawn) continue;

            if (near && fullyFront && c.Dist < 140f)
            {
                // impasto field strokes inside the cell
                uint sd = c.Seed;
                ushort lite = _fieldLights[fieldIdx];
                lite = Lerp565(lite, ColHorizonFog, fogT * 0.6f);
                int strokes = c.Dist < 75f ? 2 : 1;
                for (int s = 0; s < strokes; s++)
                {
                    float u = 0.18f + 0.5f * Hash01(sd + (uint)(s * 37 + 11));
                    float v = 0.18f + 0.5f * Hash01(sd * 3u + (uint)(s * 53 + 7));
                    float du = 0.20f + 0.14f * Hash01(sd + (uint)(s * 71 + 3));
                    float dv = 0.05f + 0.16f * Hash01(sd + (uint)(s * 97 + 5));
                    float ax = Bilerp(q0x, q1x, q2x, q3x, u, v), ay = Bilerp(q0y, q1y, q2y, q3y, u, v);
                    float bx = Bilerp(q0x, q1x, q2x, q3x, MathF.Min(0.94f, u + du), MathF.Min(0.94f, v + dv));
                    float by = Bilerp(q0y, q1y, q2y, q3y, MathF.Min(0.94f, u + du), MathF.Min(0.94f, v + dv));
                    DrawLine((int)ax, (int)ay, (int)bx, (int)by, s == 0 ? lite : Darken(col, 0.16f));
                }
            }
            if (near && c.Prop != 0)
            {
                float propX = x0 + cs * (0.30f + 0.40f * Hash01(c.Seed + 3u));
                float propZ = z0 + cs * (0.30f + 0.40f * Hash01(c.Seed + 7u));
                float baseY = TerrainHeight(propX, propZ);
                if (c.Prop == 1) DrawHouse(propX, propZ, baseY, c.Seed, false);
                else if (c.Prop == 3) DrawChurch(propX, propZ, baseY, c.Seed);
                else DrawCypressCluster(propX, propZ, baseY, c.Seed);
            }
        }
    }

    private static float Bilerp(float a, float b, float c, float d, float u, float v)
    {
        float top = a + (b - a) * u, bot = d + (c - d) * u;
        return top + (bot - top) * v;
    }

    // ------------------------------------------------------- polygon plumbing
    private bool DrawWorldQuad(V3 a, V3 b, V3 c, V3 d, ushort color,
        out float q0x, out float q0y, out float q1x, out float q1y, out float q2x, out float q2y, out float q3x, out float q3y, out bool fullyFront)
    {
        q0x = q0y = q1x = q1y = q2x = q2y = q3x = q3y = 0;
        fullyFront = false;
        const float NearZ = 0.85f;
        V3 ca = CamTransform(a.X, a.Y, a.Z), cb = CamTransform(b.X, b.Y, b.Z);
        V3 cc = CamTransform(c.X, c.Y, c.Z), cd = CamTransform(d.X, d.Y, d.Z);
        // trivial reject: all behind camera or all to one side of the frustum
        if (ca.Z < NearZ && cb.Z < NearZ && cc.Z < NearZ && cd.Z < NearZ) return false;
        float sxA, syA, sxB, syB, sxC, syC, sxD, syD;
        if (ca.Z >= NearZ && cb.Z >= NearZ && cc.Z >= NearZ && cd.Z >= NearZ)
        {
            fullyFront = true;
            ProjectCam(ca, out sxA, out syA); ProjectCam(cb, out sxB, out syB);
            ProjectCam(cc, out sxC, out syC); ProjectCam(cd, out sxD, out syD);
            float minX = MathF.Min(MathF.Min(sxA, sxB), MathF.Min(sxC, sxD));
            float maxX = MathF.Max(MathF.Max(sxA, sxB), MathF.Max(sxC, sxD));
            float minY = MathF.Min(MathF.Min(syA, syB), MathF.Min(syC, syD));
            float maxY = MathF.Max(MathF.Max(syA, syB), MathF.Max(syC, syD));
            if (maxX < 0 || minX >= LW || maxY < 0 || minY >= LH) return false;
            q0x = sxA; q0y = syA; q1x = sxB; q1y = syB; q2x = sxC; q2y = syC; q3x = sxD; q3y = syD;
            float* xs = stackalloc float[4]; float* ys = stackalloc float[4];
            xs[0] = sxA; ys[0] = syA; xs[1] = sxB; ys[1] = syB; xs[2] = sxC; ys[2] = syC; xs[3] = sxD; ys[3] = syD;
            FillScreenPoly(xs, ys, 4, color);
            return true;
        }

        // near-plane clip (Sutherland-Hodgman) against z = NearZ
        V3* inP = stackalloc V3[4]; V3* outP = stackalloc V3[8];
        inP[0] = ca; inP[1] = cb; inP[2] = cc; inP[3] = cd;
        int n = 0;
        for (int i = 0; i < 4; i++)
        {
            V3 p = inP[i], q = inP[(i + 1) & 3];
            bool pin = p.Z >= NearZ, qin = q.Z >= NearZ;
            if (pin) outP[n++] = p;
            if (pin != qin)
            {
                float t = (NearZ - p.Z) / (q.Z - p.Z);
                outP[n++] = new V3 { X = p.X + (q.X - p.X) * t, Y = p.Y + (q.Y - p.Y) * t, Z = NearZ };
            }
        }
        if (n < 3) return false;
        float* xs2 = stackalloc float[8]; float* ys2 = stackalloc float[8];
        for (int i = 0; i < n; i++) ProjectCam(outP[i], out xs2[i], out ys2[i]);
        FillScreenPoly(xs2, ys2, n, color);
        return true;
    }

    private void ProjectCam(V3 c, out float sx, out float sy)
    {
        float inv = _fovF / MathF.Max(0.05f, c.Z);
        sx = LW * 0.5f + c.X * inv + _screenShakeX;
        sy = _horizonY - c.Y * inv + _screenShakeY;
    }

    private void DrawWorldPoly(V3* wpts, int n, ushort color, bool outline = false, ushort outlineColor = 0)
    {
        const float NearZ = 0.35f;
        V3* cam = stackalloc V3[8];
        V3* clipped = stackalloc V3[16];
        for (int i = 0; i < n; i++) cam[i] = CamTransform(wpts[i].X, wpts[i].Y, wpts[i].Z);
        int cn = 0;
        for (int i = 0; i < n; i++)
        {
            V3 p = cam[i], q = cam[(i + 1) % n];
            bool pin = p.Z >= NearZ, qin = q.Z >= NearZ;
            if (pin) clipped[cn++] = p;
            if (pin != qin)
            {
                float t = (NearZ - p.Z) / (q.Z - p.Z);
                clipped[cn++] = new V3 { X = p.X + (q.X - p.X) * t, Y = p.Y + (q.Y - p.Y) * t, Z = NearZ };
            }
        }
        if (cn < 3) return;
        float* xs = stackalloc float[16]; float* ys = stackalloc float[16];
        for (int i = 0; i < cn; i++) ProjectCam(clipped[i], out xs[i], out ys[i]);
        FillScreenPoly(xs, ys, cn, color);
        if (outline)
        {
            for (int i = 0; i < cn; i++)
            {
                int j = (i + 1) % cn;
                DrawLine((int)xs[i], (int)ys[i], (int)xs[j], (int)ys[j], outlineColor == 0 ? C(9, 17, 38) : outlineColor);
            }
        }
    }

    private void FillScreenPoly(float* xs, float* ys, int n, ushort color)
    {
        // clip to screen bounds and scan-convert (convex polygon)
        float minY = ys[0], maxY = ys[0];
        float minX = xs[0], maxX = xs[0];
        for (int i = 1; i < n; i++)
        {
            if (ys[i] < minY) minY = ys[i]; if (ys[i] > maxY) maxY = ys[i];
            if (xs[i] < minX) minX = xs[i]; if (xs[i] > maxX) maxX = xs[i];
        }
        if (maxX < 0 || minX >= LW || maxY < 0 || minY >= LH) return;
        int y0 = Math.Max(0, (int)MathF.Floor(minY + 0.5f));
        int y1 = Math.Min(LH - 1, (int)MathF.Ceiling(maxY - 0.5f));
        float* ix = stackalloc float[16];
        for (int y = y0; y <= y1; y++)
        {
            float py = y + 0.5f;
            int cnt = 0;
            for (int i = 0; i < n; i++)
            {
                int j = (i + 1) % n;
                float yi = ys[i], yj = ys[j];
                if ((yi <= py && yj > py) || (yj <= py && yi > py))
                {
                    float t = (py - yi) / (yj - yi);
                    ix[cnt++] = xs[i] + (xs[j] - xs[i]) * t;
                }
            }
            if (cnt < 2) continue;
            // insertion sort (cnt is tiny)
            for (int a = 1; a < cnt; a++)
            {
                float v = ix[a]; int b = a - 1;
                while (b >= 0 && ix[b] > v) { ix[b + 1] = ix[b]; b--; }
                ix[b + 1] = v;
            }
            ushort* row = _lo + y * LW;
            for (int a = 0; a + 1 < cnt; a += 2)
            {
                int xa = (int)MathF.Ceiling(ix[a] - 0.5f);
                int xb = (int)MathF.Ceiling(ix[a + 1] - 0.5f) - 1;
                if (xb < 0 || xa >= LW) continue;
                if (xa < 0) xa = 0;
                if (xb >= LW) xb = LW - 1;
                for (int x = xa; x <= xb; x++) row[x] = color;
            }
        }
    }

    private void DrawLine(int x0, int y0, int x1, int y1, ushort color)
    {
        if (x0 < -400) x0 = -400; if (x0 > 800) x0 = 800;
        if (y0 < -400) y0 = -400; if (y0 > 800) y0 = 800;
        if (x1 < -400) x1 = -400; if (x1 > 800) x1 = 800;
        if (y1 < -400) y1 = -400; if (y1 > 800) y1 = 800;
        int dx = Math.Abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
        int dy = -Math.Abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
        int err = dx + dy;
        while (true)
        {
            if ((uint)x0 < LW && (uint)y0 < LH) _lo[y0 * LW + x0] = color;
            if (x0 == x1 && y0 == y1) break;
            int e2 = 2 * err;
            if (e2 >= dy) { err += dy; x0 += sx; }
            if (e2 <= dx) { err += dx; y0 += sy; }
        }
    }

    private void FillRect(int x, int y, int w, int h, ushort color)
    {
        if (x < 0) { w += x; x = 0; }
        if (y < 0) { h += y; y = 0; }
        if (x + w > LW) w = LW - x;
        if (y + h > LH) h = LH - y;
        if (w <= 0 || h <= 0) return;
        for (int yy = y; yy < y + h; yy++)
        {
            ushort* row = _lo + yy * LW + x;
            for (int xx = 0; xx < w; xx++) row[xx] = color;
        }
    }

    private void PutPx(int x, int y, ushort c)
    {
        if ((uint)x < LW && (uint)y < LH) _lo[y * LW + x] = c;
    }

    // ------------------------------------------------------------------ props
    private void DrawHouse(float wx, float wz, float baseY, uint seed, bool big)
    {
        float hw = big ? 3.0f : 2.0f + Hash01(seed + 1u) * 0.8f;
        float hd = big ? 3.4f : 2.0f + Hash01(seed + 2u) * 0.8f;
        float wallH = big ? 5.0f : 2.6f + Hash01(seed + 3u) * 1.1f;
        float roofH = big ? 4.8f : 2.2f + Hash01(seed + 4u) * 1.0f;
        float y0 = baseY - 0.25f, y1 = baseY + wallH;
        ushort wallLight = big ? C(120, 132, 168) : C(205, 151, 82);
        ushort wallMid = big ? C(85, 98, 137) : C(156, 105, 62);
        ushort wallShade = big ? C(49, 62, 102) : C(103, 68, 50);
        ushort roofA = big ? C(31, 53, 103) : C(35, 61, 112);
        ushort roofB = big ? C(24, 41, 86) : C(26, 45, 91);
        bool camPlusX = _camX > wx, camPlusZ = _camZ > wz;
        float x0 = wx - hw, x1 = wx + hw, z0 = wz - hd, z1 = wz + hd;
        // walls facing camera
        if (camPlusZ) DrawWorldPoly4(x0, y0, z1, x1, y0, z1, x1, y1, z1, x0, y1, z1, Hash01(seed) > 0.5f ? wallLight : wallMid);
        else DrawWorldPoly4(x0, y0, z0, x1, y0, z0, x1, y1, z0, x0, y1, z0, wallMid);
        if (camPlusX) DrawWorldPoly4(x1, y0, z0, x1, y0, z1, x1, y1, z1, x1, y1, z0, wallLight);
        else DrawWorldPoly4(x0, y0, z0, x0, y0, z1, x0, y1, z1, x0, y1, z0, wallShade);
        // roof pyramid, only camera-facing triangles
        float apexY = y1 + roofH;
        DrawWorldPoly3(wx, apexY, wz, x0, y1, z1, x1, y1, z1, roofA);
        DrawWorldPoly3(wx, apexY, wz, x1, y1, z1, x1, y1, z0, roofB);
        DrawWorldPoly3(wx, apexY, wz, x0, y1, z0, x0, y1, z1, roofB);
        DrawWorldPoly3(wx, apexY, wz, x1, y1, z0, x0, y1, z0, roofA);
        // glowing windows on the camera-facing wall(s)
        float ww = hw * 0.34f, wh = MathF.Min(1.15f, wallH * 0.36f);
        float wy0 = baseY + wallH * 0.42f, wy1 = wy0 + wh;
        ushort glow = Hash01(seed + 5u) > 0.25f ? C(255, 211, 91) : C(255, 166, 65);
        if (camPlusZ)
        {
            float zf = z1 + 0.04f;
            DrawWorldPoly4(wx - ww, wy0, zf, wx + ww, wy0, zf, wx + ww, wy1, zf, wx - ww, wy1, zf, glow);
            if (hw > 2.3f) DrawWorldPoly4(wx + ww * 2.1f, wy0, zf, wx + ww * 3.0f, wy0, zf, wx + ww * 3.0f, wy1, zf, wx + ww * 2.1f, wy1, zf, Darken(glow, 0.25f));
        }
        else
        {
            float zf = z0 - 0.04f;
            DrawWorldPoly4(wx - ww, wy0, zf, wx + ww, wy0, zf, wx + ww, wy1, zf, wx - ww, wy1, zf, glow);
        }
        if (camPlusX)
        {
            float xf = x1 + 0.04f;
            DrawWorldPoly4(xf, wy0, wz - ww, xf, wy0, wz + ww, xf, wy1, wz + ww, xf, wy1, wz - ww, glow);
        }
        else
        {
            float xf = x0 - 0.04f;
            DrawWorldPoly4(xf, wy0, wz - ww, xf, wy0, wz + ww, xf, wy1, wz + ww, xf, wy1, wz - ww, glow);
        }
        _ = rngUnused;
    }
    private const int rngUnused = 0;

    private void DrawChurch(float wx, float wz, float baseY, uint seed)
    {
        // nave
        float nx = 3.1f, nz = 4.2f, nh = 4.6f;
        DrawBox(wx, wz, nx, nz, baseY, nh, C(128, 114, 132), C(80, 78, 112), C(32, 50, 98), seed);
        // tower with spire
        float tx = wx + 0.3f, tz = wz - 1.2f, tw = 1.8f, th = 8.2f;
        DrawBox(tx, tz, tw, tw, baseY, th, C(142, 128, 139), C(95, 90, 124), C(36, 56, 108), seed + 9u);
        float apex = baseY + th + 6.0f, y = baseY + th;
        DrawWorldPoly3(tx, apex, tz, tx - tw - 0.2f, y, tz + tw + 0.2f, tx + tw + 0.2f, y, tz + tw + 0.2f, C(27, 46, 95));
        DrawWorldPoly3(tx, apex, tz, tx + tw + 0.2f, y, tz + tw + 0.2f, tx + tw + 0.2f, y, tz - tw - 0.2f, C(23, 38, 82));
        DrawWorldPoly3(tx, apex, tz, tx + tw + 0.2f, y, tz - tw - 0.2f, tx - tw - 0.2f, y, tz - tw - 0.2f, C(27, 46, 95));
        DrawWorldPoly3(tx, apex, tz, tx - tw - 0.2f, y, tz - tw - 0.2f, tx - tw - 0.2f, y, tz + tw + 0.2f, C(23, 38, 82));
        // warm window
        float zf = tz + (camPlusZ(_camZ, tz) ? tw + 0.04f : -tw - 0.04f);
        DrawWorldPoly4(tx - 0.55f, baseY + th * 0.55f, zf, tx + 0.55f, baseY + th * 0.55f, zf, tx + 0.55f, baseY + th * 0.55f + 1.7f, zf, tx - 0.55f, baseY + th * 0.55f + 1.7f, zf, C(255, 219, 112));
    }

    private static bool camPlusZ(float camZ, float z) => camZ > z;

    private void DrawBox(float wx, float wz, float hx, float hz, float baseY, float h, ushort colX, ushort colZ, ushort roof, uint seed)
    {
        float x0 = wx - hx, x1 = wx + hx, z0 = wz - hz, z1 = wz + hz, y0 = baseY - 0.2f, y1 = baseY + h;
        if (_camZ > wz) DrawWorldPoly4(x0, y0, z1, x1, y0, z1, x1, y1, z1, x0, y1, z1, colZ);
        else DrawWorldPoly4(x0, y0, z0, x1, y0, z0, x1, y1, z0, x0, y1, z0, Darken(colZ, 0.15f));
        if (_camX > wx) DrawWorldPoly4(x1, y0, z1, x1, y0, z0, x1, y1, z0, x1, y1, z1, colX);
        else DrawWorldPoly4(x0, y0, z0, x0, y0, z1, x0, y1, z1, x0, y1, z0, Darken(colX, 0.2f));
        // simple hip roof
        float apex = y1 + 2.6f;
        DrawWorldPoly3(wx, apex, wz, x0, y1, z1, x1, y1, z1, roof);
        DrawWorldPoly3(wx, apex, wz, x1, y1, z1, x1, y1, z0, Darken(roof, 0.12f));
        DrawWorldPoly3(wx, apex, wz, x0, y1, z0, x0, y1, z1, Darken(roof, 0.12f));
        DrawWorldPoly3(wx, apex, wz, x1, y1, z0, x0, y1, z0, Darken(roof, 0.12f));
        _ = seed;
    }

    private void DrawWorldPoly4(float x0, float y0, float z0, float x1, float y1, float z1, float x2, float y2, float z2, float x3, float y3, float z3, ushort color)
    {
        V3* p = stackalloc V3[4];
        p[0] = new V3 { X = x0, Y = y0, Z = z0 }; p[1] = new V3 { X = x1, Y = y1, Z = z1 };
        p[2] = new V3 { X = x2, Y = y2, Z = z2 }; p[3] = new V3 { X = x3, Y = y3, Z = z3 };
        DrawWorldPoly(p, 4, color);
    }

    private void DrawWorldPoly3(float x0, float y0, float z0, float x1, float y1, float z1, float x2, float y2, float z2, ushort color)
    {
        V3* p = stackalloc V3[3];
        p[0] = new V3 { X = x0, Y = y0, Z = z0 }; p[1] = new V3 { X = x1, Y = y1, Z = z1 }; p[2] = new V3 { X = x2, Y = y2, Z = z2 };
        DrawWorldPoly(p, 3, color);
    }

    private void DrawCypressCluster(float wx, float wz, float baseY, uint seed)
    {
        int n = Hash01(seed + 11u) > 0.55f ? 2 : 1;
        for (int i = 0; i < n; i++)
        {
            float ox = (i == 0 ? 0f : (Hash01(seed + 13u) - 0.3f) * 3.6f);
            float oz = (i == 0 ? 0f : (Hash01(seed + 17u) - 0.5f) * 3.2f);
            float h = 7.5f + Hash01(seed + (uint)(19 + i * 5)) * 5.5f;
            DrawCypress(wx + ox, wz + oz, TerrainHeight(wx + ox, wz + oz), h, Hash01(seed + (uint)(23 + i * 7)) * 6.28f);
        }
    }

    private void DrawCypress(float wx, float wz, float baseY, float height, float seed)
    {
        var b = CamTransform(wx, baseY, wz);
        var t = CamTransform(wx, baseY + height, wz);
        if (b.Z < 1.2f || t.Z < 1.2f) return;
        ProjectCam(b, out float bx, out float by); ProjectCam(t, out float tx, out float ty);
        float hpx = by - ty;
        if (hpx < 3.5f) return;
        if (by < -4 || ty > LH + 4 || bx < -20 || bx > LW + 20) return;
        if (hpx > 96f) hpx = 96f;
        float maxW = Math.Clamp(hpx * 0.13f + 0.8f, 1.2f, 8.5f);
        int yTop = Math.Max(0, (int)ty);
        int yBot = Math.Min(LH - 1, (int)by);
        ushort dark = C(7, 22, 30), mid = C(12, 40, 43), hi = C(22, 66, 64), moonHi = C(120, 142, 87);
        for (int y = yTop; y <= yBot; y++)
        {
            float k = (y - ty) / hpx; // 0 top .. 1 base
            if (k < 0f) k = 0f; else if (k > 1f) k = 1f;
            float profile = MathF.Pow(1f - k, 0.62f) * (0.62f + 0.42f * MathF.Sin(k * 5.2f + 0.8f));
            float w = maxW * MathF.Max(0.05f, profile);
            float bend = MathF.Sin(k * 3.6f + seed) * maxW * 0.38f * (0.4f + k * 0.6f);
            float cx = tx + (bx - tx) * k + bend;
            int xa = (int)MathF.Round(cx - w), xb = (int)MathF.Round(cx + w);
            if (xb < 0 || xa >= LW) continue;
            if (xa < 0) xa = 0; if (xb >= LW) xb = LW - 1;
            ushort* row = _lo + y * LW;
            for (int x = xa; x <= xb; x++)
            {
                float u = (x - cx) / MathF.Max(0.8f, w);
                ushort c = dark;
                if (u < -0.15f && u > -0.78f && k < 0.86f) c = mid;
                if (u < -0.30f && u > -0.55f && k < 0.7f && ((y + (int)seed) & 1) == 0) c = hi;
                if (u > 0.25f && u < 0.6f && k < 0.45f && ((y + (int)(seed * 3)) & 2) == 0) c = hi;
                if (u > 0.55f && u < 0.8f && k > 0.55f && ((y + (int)seed) & 3) == 0) c = moonHi;
                row[x] = c;
            }
        }
    }

    // ------------------------------------------------------------- plane model
    private V3 PlanePoint(float lx, float ly, float lz)
    {
        const float ms = 0.90f;
        lx *= ms; ly *= ms; lz *= ms;
        float cy = MathF.Cos(_yaw), sy = MathF.Sin(_yaw);
        float cp = MathF.Cos(_pitch), sp = MathF.Sin(_pitch);
        float cr = MathF.Cos(_roll), sr = MathF.Sin(_roll);
        // forward, right, up with roll applied around forward
        float fx = sy * cp, fy = sp, fz = cy * cp;
        float rx0 = cy, ry0 = 0f, rz0 = -sy;
        float ux0 = -sy * sp, uy0 = cp, uz0 = -cy * sp;
        float rx = rx0 * cr + ux0 * sr, ry = ry0 * cr + uy0 * sr, rz = rz0 * cr + uz0 * sr;
        float ux = ux0 * cr - rx0 * sr, uy = uy0 * cr - ry0 * sr, uz = uz0 * cr - rz0 * sr;
        return new V3
        {
            X = _px + rx * lx + ux * ly + fx * lz,
            Y = _py + ry * lx + uy * ly + fy * lz,
            Z = _pz + rz * lx + uz * ly + fz * lz
        };
    }

    private void DrawPlane()
    {
        // Build faces in camera space and depth sort (far first).
        PFace* faces = stackalloc PFace[48];
        int nf = 0;
        void AddQuad(V3 a, V3 b, V3 c, V3 d, ushort col, bool outline = true)
        {
            if (nf >= 48) return;
            ref PFace f = ref faces[nf];
            f.N = 4; f.Color = col; f.Outline = (byte)(outline ? 1 : 0);
            V3 p0 = CamTransform(a.X, a.Y, a.Z), p1 = CamTransform(b.X, b.Y, b.Z), p2 = CamTransform(c.X, c.Y, c.Z), p3 = CamTransform(d.X, d.Y, d.Z);
            if (p0.Z < 0.25f || p1.Z < 0.25f || p2.Z < 0.25f || p3.Z < 0.25f) return;
            f.X[0] = p0.X; f.Y[0] = p0.Y; f.Z[0] = p0.Z;
            f.X[1] = p1.X; f.Y[1] = p1.Y; f.Z[1] = p1.Z;
            f.X[2] = p2.X; f.Y[2] = p2.Y; f.Z[2] = p2.Z;
            f.X[3] = p3.X; f.Y[3] = p3.Y; f.Z[3] = p3.Z;
            f.Depth = (p0.Z + p1.Z + p2.Z + p3.Z) * 0.25f;
            nf++;
        }
        V3 P(float x, float y, float z) => PlanePoint(x, y, z);

        ushort cream = C(247, 223, 158), cream2 = C(235, 198, 118), creamDark = C(176, 131, 79);
        ushort orange = C(238, 113, 48), orangeDark = C(184, 75, 39), orangeLight = C(255, 151, 67);
        ushort cobalt = C(38, 87, 168), cobaltLight = C(61, 122, 204), cobaltDark = C(22, 51, 112);
        ushort belly = C(92, 59, 65), ink = C(10, 18, 38), glass = C(27, 96, 124), glassHi = C(109, 205, 218);

        // fuselage: bottom, sides, top (long box), slightly tapered tail
        AddQuad(P(-0.30f, -0.34f, -2.45f), P(0.30f, -0.34f, -2.45f), P(0.42f, -0.38f, 2.25f), P(-0.42f, -0.38f, 2.25f), belly);
        AddQuad(P(-0.42f, -0.38f, 2.25f), P(-0.42f, 0.40f, 2.25f), P(-0.30f, 0.36f, -2.45f), P(-0.30f, -0.34f, -2.45f), orangeDark);
        AddQuad(P(0.42f, -0.38f, 2.25f), P(0.30f, -0.34f, -2.45f), P(0.30f, 0.36f, -2.45f), P(0.42f, 0.40f, 2.25f), cream2);
        AddQuad(P(-0.30f, 0.36f, -2.45f), P(0.30f, 0.36f, -2.45f), P(0.42f, 0.40f, 2.25f), P(-0.42f, 0.40f, 2.25f), cream);
        // engine cowling (orange)
        AddQuad(P(-0.48f, -0.34f, 2.25f), P(0.48f, -0.34f, 2.25f), P(0.48f, -0.34f, 3.0f), P(-0.48f, -0.34f, 3.0f), orangeDark);
        AddQuad(P(-0.48f, -0.34f, 3.0f), P(-0.48f, 0.42f, 3.0f), P(-0.48f, 0.42f, 2.25f), P(-0.48f, -0.34f, 2.25f), orangeDark);
        AddQuad(P(0.48f, -0.34f, 3.0f), P(0.48f, -0.34f, 2.25f), P(0.48f, 0.42f, 2.25f), P(0.48f, 0.42f, 3.0f), orange);
        AddQuad(P(-0.48f, 0.42f, 2.25f), P(0.48f, 0.42f, 2.25f), P(0.48f, 0.42f, 3.0f), P(-0.48f, 0.42f, 3.0f), orangeLight);
        AddQuad(P(-0.48f, -0.34f, 3.0f), P(0.48f, -0.34f, 3.0f), P(0.48f, 0.42f, 3.0f), P(-0.48f, 0.42f, 3.0f), ink, false);
        // tail fin
        AddQuad(P(0.07f, 0.40f, -2.48f), P(0.07f, 1.48f, -2.28f), P(0.07f, 1.48f, -1.72f), P(0.07f, 0.40f, -1.60f), orange);
        AddQuad(P(-0.07f, 0.40f, -2.48f), P(-0.07f, 0.40f, -1.60f), P(-0.07f, 1.48f, -1.72f), P(-0.07f, 1.48f, -2.28f), orangeDark);
        AddQuad(P(-0.07f, 1.48f, -2.28f), P(0.07f, 1.48f, -2.28f), P(0.07f, 1.48f, -1.72f), P(-0.07f, 1.48f, -1.72f), orangeLight);
        // cream fin stripe
        AddQuad(P(0.075f, 0.82f, -2.38f), P(0.075f, 1.14f, -2.32f), P(0.075f, 1.14f, -2.03f), P(0.075f, 0.82f, -1.96f), cream, false);
        // horizontal stabilisers
        AddQuad(P(-1.62f, 0.31f, -2.05f), P(-0.30f, 0.34f, -2.42f), P(-0.30f, 0.34f, -1.62f), P(-1.62f, 0.31f, -1.76f), cream2);
        AddQuad(P(0.30f, 0.34f, -2.42f), P(1.62f, 0.31f, -2.05f), P(1.62f, 0.31f, -1.76f), P(0.30f, 0.34f, -1.62f), cream);
        AddQuad(P(-1.62f, 0.25f, -2.05f), P(-1.62f, 0.25f, -1.76f), P(-0.30f, 0.27f, -1.62f), P(-0.30f, 0.27f, -2.42f), orangeDark);
        AddQuad(P(1.62f, 0.25f, -1.76f), P(1.62f, 0.25f, -2.05f), P(0.30f, 0.27f, -2.42f), P(0.30f, 0.27f, -1.62f), orangeDark);
        // stabiliser orange tips
        AddQuad(P(-1.62f, 0.316f, -2.05f), P(-1.20f, 0.325f, -2.14f), P(-1.20f, 0.325f, -1.87f), P(-1.62f, 0.316f, -1.76f), orange);
        AddQuad(P(1.20f, 0.325f, -2.14f), P(1.62f, 0.316f, -2.05f), P(1.62f, 0.316f, -1.76f), P(1.20f, 0.325f, -1.87f), orange);

        // wings: top panels (cream root/mid, orange tips), cobalt leading edge, dark underside
        float wy = 0.40f, wyb = 0.25f;
        for (int side = -1; side <= 1; side += 2)
        {
            float s = side;
            // inner panel
            V3 r0 = P(s * 0.42f, wy, -0.25f), r1 = P(s * 1.55f, wy, 0.08f), r2 = P(s * 1.55f, wy, 1.66f), r3 = P(s * 0.42f, wy, 1.98f);
            AddQuad(side < 0 ? r1 : r0, side < 0 ? r0 : r1, side < 0 ? r3 : r2, side < 0 ? r2 : r3, cream);
            // mid panel
            V3 m0 = P(s * 1.55f, wy, 0.08f), m1 = P(s * 2.62f, wy, 0.38f), m2 = P(s * 2.62f, wy, 1.40f), m3 = P(s * 1.55f, wy, 1.66f);
            AddQuad(side < 0 ? m1 : m0, side < 0 ? m0 : m1, side < 0 ? m3 : m2, side < 0 ? m2 : m3, cream2);
            // outer tip panel
            V3 o0 = P(s * 2.62f, wy, 0.38f), o1 = P(s * 3.66f, wy, 0.68f), o2 = P(s * 3.66f, wy, 1.12f), o3 = P(s * 2.62f, wy, 1.40f);
            AddQuad(side < 0 ? o1 : o0, side < 0 ? o0 : o1, side < 0 ? o3 : o2, side < 0 ? o2 : o3, orange);
            // cobalt stripe across mid panel
            AddQuad(P(s * 1.86f, wy + 0.012f, 0.22f), P(s * 2.20f, wy + 0.012f, 0.30f), P(s * 2.20f, wy + 0.012f, 1.47f), P(s * 1.86f, wy + 0.012f, 1.56f), cobalt, false);
            AddQuad(P(s * 2.84f, wy + 0.012f, 0.50f), P(s * 3.06f, wy + 0.012f, 0.56f), P(s * 3.06f, wy + 0.012f, 1.20f), P(s * 2.84f, wy + 0.012f, 1.31f), cream, false);
            // leading edge cobalt
            AddQuad(P(s * 0.42f, wy + 0.014f, 1.76f), P(s * 1.55f, wy + 0.014f, 1.45f), P(s * 1.55f, wy + 0.014f, 1.66f), P(s * 0.42f, wy + 0.014f, 1.98f), cobalt, false);
            AddQuad(P(s * 1.55f, wy + 0.014f, 1.45f), P(s * 2.62f, wy + 0.014f, 1.20f), P(s * 2.62f, wy + 0.014f, 1.40f), P(s * 1.55f, wy + 0.014f, 1.66f), cobaltLight, false);
            AddQuad(P(s * 2.62f, wy + 0.014f, 1.20f), P(s * 3.66f, wy + 0.014f, 0.94f), P(s * 3.66f, wy + 0.014f, 1.12f), P(s * 2.62f, wy + 0.014f, 1.40f), cream, false);
            // underside + rear thickness
            V3 u0 = P(s * 0.42f, wyb, -0.25f), u1 = P(s * 1.55f, wyb, 0.08f), u2 = P(s * 2.62f, wyb, 0.38f), u3 = P(s * 3.66f, wyb, 0.68f);
            V3 u4 = P(s * 0.42f, wyb, 1.98f), u5 = P(s * 1.55f, wyb, 1.66f), u6 = P(s * 2.62f, wyb, 1.40f), u7 = P(s * 3.66f, wyb, 1.12f);
            AddQuad(side < 0 ? u4 : u3, side < 0 ? u3 : u4, side < 0 ? u2 : u1, side < 0 ? u1 : u2, belly, false); // dummy rear tip underside
            AddQuad(side < 0 ? u4 : u0, side < 0 ? u0 : u4, side < 0 ? u1 : u5, side < 0 ? u5 : u1, orangeDark, false); // will be hidden mostly
            AddQuad(u0, u1, u5, u4, belly, false);
            AddQuad(u1, u2, u6, u5, belly, false);
            AddQuad(u2, u3, u7, u6, belly, false);
            // trailing edge thickness strip
            AddQuad(P(s * 0.42f, wy, -0.25f), P(s * 0.42f, wyb, -0.25f), P(s * 1.55f, wyb, 0.08f), P(s * 1.55f, wy, 0.08f), creamDark, false);
            AddQuad(P(s * 1.55f, wy, 0.08f), P(s * 1.55f, wyb, 0.08f), P(s * 2.62f, wyb, 0.38f), P(s * 2.62f, wy, 0.38f), creamDark, false);
            AddQuad(P(s * 2.62f, wy, 0.38f), P(s * 2.62f, wyb, 0.38f), P(s * 3.66f, wyb, 0.68f), P(s * 3.66f, wy, 0.68f), orangeDark, false);
            // wingtip end cap
            AddQuad(P(s * 3.66f, wy + 0.01f, 0.68f), P(s * 3.66f, wyb, 0.68f), P(s * 3.66f, wyb, 1.12f), P(s * 3.66f, wy + 0.01f, 1.12f), orangeDark);
        }

        // cockpit: leather rim + teal canopy glass with highlight
        AddQuad(P(-0.39f, 0.415f, 0.30f), P(0.39f, 0.415f, 0.30f), P(0.39f, 0.415f, 1.58f), P(-0.39f, 0.415f, 1.58f), C(94, 54, 41));
        AddQuad(P(-0.35f, 0.42f, 0.44f), P(0.35f, 0.42f, 0.44f), P(0.27f, 0.86f, 0.72f), P(-0.27f, 0.86f, 0.72f), glass);
        AddQuad(P(-0.27f, 0.86f, 0.72f), P(0.27f, 0.86f, 0.72f), P(0.27f, 0.86f, 1.36f), P(-0.27f, 0.86f, 1.36f), glassHi);
        AddQuad(P(-0.27f, 0.86f, 1.36f), P(0.27f, 0.86f, 1.36f), P(0.35f, 0.42f, 1.56f), P(-0.35f, 0.42f, 1.56f), glass);
        AddQuad(P(-0.345f, 0.43f, 0.46f), P(-0.35f, 0.42f, 1.54f), P(-0.27f, 0.86f, 1.34f), P(-0.27f, 0.86f, 0.74f), cobaltDark);
        AddQuad(P(0.345f, 0.43f, 0.46f), P(0.27f, 0.86f, 0.74f), P(0.27f, 0.86f, 1.34f), P(0.35f, 0.42f, 1.54f), cobaltDark);
        // glass highlight strips (no outline)
        AddQuad(P(-0.08f, 0.872f, 0.86f), P(0.02f, 0.872f, 0.86f), P(0.02f, 0.872f, 1.18f), P(-0.08f, 0.872f, 1.18f), C(196, 242, 236), false);

        // sort faces far -> near (insertion sort, nf <= 48)
        for (int i = 1; i < nf; i++)
        {
            PFace key = faces[i];
            int j = i - 1;
            while (j >= 0 && faces[j].Depth < key.Depth) { faces[j + 1] = faces[j]; j--; }
            faces[j + 1] = key;
        }
        float* xs = stackalloc float[8]; float* ys = stackalloc float[8];
        for (int fi = 0; fi < nf; fi++)
        {
            ref PFace f = ref faces[fi];
            for (int i = 0; i < f.N; i++)
            {
                float inv = _fovF / MathF.Max(0.05f, f.Z[i]);
                xs[i] = LW * 0.5f + f.X[i] * inv + _screenShakeX;
                ys[i] = _horizonY - f.Y[i] * inv + _screenShakeY;
            }
            FillScreenPoly(xs, ys, f.N, f.Color);
            if (f.Outline != 0)
            {
                for (int i = 0; i < f.N; i++)
                {
                    int j = (i + 1) % f.N;
                    DrawLine((int)xs[i], (int)ys[i], (int)xs[j], (int)ys[j], ink);
                }
            }
        }

        // propeller blur disc, drawn over the nose
        var nose = CamTransform(PlanePoint(0f, 0.04f, 3.12f).X, PlanePoint(0f, 0.04f, 3.12f).Y, PlanePoint(0f, 0.04f, 3.12f).Z);
        if (nose.Z > 1f)
        {
            ProjectCam(nose, out float nx, out float ny);
            float rad = 1.28f * _fovF / nose.Z;
            int rings = 12;
            for (int i = 0; i < rings; i++)
            {
                float a = i * (6.2832f / rings) + _propPhase * 0.35f;
                float rr = rad * (0.82f + 0.18f * MathF.Sin(a * 2f + _propPhase));
                int px = (int)(nx + MathF.Cos(a) * rr * 0.95f);
                int py = (int)(ny + MathF.Sin(a) * rr * 0.62f);
                PutPx(px, py, i % 2 == 0 ? C(255, 226, 146) : C(234, 150, 68));
                if ((i & 1) == 0) { PutPx(px + 1, py, C(190, 116, 62)); PutPx(px, py + 1, C(190, 116, 62)); }
            }
            FillCircleInt((int)nx, (int)ny, Math.Max(1.5f, rad * 0.22f), C(35, 24, 28));
            PutPx((int)nx, (int)ny, C(255, 200, 96));
        }

        // boost exhaust flare
        if (_boostAmount > 0.12f)
        {
            var ex = PlanePoint(0f, 0.0f, -2.5f);
            var c = CamTransform(ex.X, ex.Y, ex.Z);
            if (c.Z > 1f)
            {
                ProjectCam(c, out float exx, out float exy);
                int n = (int)(_boostAmount * 6f);
                for (int i = 0; i < n; i++)
                {
                    float frac = i / (float)Math.Max(1, n);
                    int px = (int)(exx + MathF.Sin(i * 2.4f + _propPhase) * (1 + frac * 2));
                    int py = (int)(exy + frac * 10f);
                    PutPx(px, py, frac < 0.35f ? C(255, 246, 190) : frac < 0.7f ? ColGold : ColOrange);
                }
            }
        }
    }

    private void FillCircleInt(int cx, int cy, float r, ushort color)
    {
        int ri = (int)MathF.Ceiling(r);
        for (int dy = -ri; dy <= ri; dy++)
            for (int dx = -ri; dx <= ri; dx++)
                if (dx * dx + dy * dy <= r * r) PutPx(cx + dx, cy + dy, color);
    }

    // --------------------------------------------------------------- enemies
    private void DrawEnemies()
    {
        // sort by camera depth, far -> near
        int* order = stackalloc int[_enemies.Length];
        float* depths = stackalloc float[_enemies.Length];
        int n = 0;
        for (int i = 0; i < _enemies.Length; i++)
        {
            var e = _enemies[i];
            if (!e.Alive) continue;
            var c = CamTransform(e.X, e.Y, e.Z);
            if (c.Z < 2f) continue;
            order[n] = i; depths[n] = c.Z; n++;
        }
        for (int i = 1; i < n; i++)
        {
            int oi = order[i]; float di = depths[i]; int j = i - 1;
            while (j >= 0 && depths[j] < di) { order[j + 1] = order[j]; depths[j + 1] = depths[j]; j--; }
            order[j + 1] = oi; depths[j + 1] = di;
        }
        for (int k = 0; k < n; k++)
        {
            var e = _enemies[order[k]];
            float cz = depths[k];
            var c = CamTransform(e.X, e.Y, e.Z);
            ProjectCam(c, out float sx, out float sy);
            float s = Math.Clamp(5.3f * e.Scale * _fovF / cz, 3.2f, 74f);
            if (sx < -s * 2 || sx > LW + s * 2 || sy < -s * 2 || sy > LH + s * 2) continue;
            DrawRaven(sx, sy, s, e);
            if (order[k] == _targetIndex && !IsManualMode)
                DrawTargetBrackets(sx, sy, s + 5f, C(255, 220, 120), 0.55f);
        }
        // manual lock brackets when the nose is near a raven
        if (IsManualMode)
        {
            int lockIdx = -1; float best = 0.22f;
            for (int i = 0; i < _enemies.Length; i++)
            {
                var e = _enemies[i]; if (!e.Alive) continue;
                float dx = e.X - _px, dy = e.Y - _py, dz = e.Z - _pz;
                float dist = MathF.Sqrt(dx * dx + dy * dy + dz * dz);
                if (dist < 8f) continue;
                float dot = (dx * _cfx + dy * _cfy + dz * _cfz) / dist;
                float a = MathF.Acos(Math.Clamp(dot, -1f, 1f));
                if (a < best) { best = a; lockIdx = i; }
            }
            if (lockIdx >= 0)
            {
                var e = _enemies[lockIdx];
                var c2 = CamTransform(e.X, e.Y, e.Z);
                if (c2.Z > 1f)
                {
                    ProjectCam(c2, out float tx, out float ty);
                    float s = Math.Clamp(5.3f * e.Scale * _fovF / c2.Z, 3.2f, 74f);
                    DrawTargetBrackets(tx, ty, s + 5f, C(255, 122, 98), 0.9f);
                }
            }
        }
    }

    private void DrawRaven(float sx, float sy, float s, Enemy e)
    {
        bool flash = e.HitFlash > 0f;
        ushort body = flash ? C(255, 250, 225) : C(8, 19, 42);
        ushort wing = flash ? C(255, 226, 160) : C(13, 31, 63);
        ushort wingHi = flash ? C(255, 255, 240) : C(43, 82, 138);
        ushort eye = flash ? C(255, 255, 255) : C(255, 178, 58);
        float flap = MathF.Sin(_time * 9f + e.Phase + e.Timer * 2f) * s * 0.52f;
        float* xs = stackalloc float[4]; float* ys = stackalloc float[4];
        // left wing
        xs[0] = sx - s * 0.10f; ys[0] = sy - s * 0.16f;
        xs[1] = sx - s * 0.55f; ys[1] = sy - s * 0.34f + flap * 0.35f;
        xs[2] = sx - s * 1.06f; ys[2] = sy - flap;
        xs[3] = sx - s * 0.44f; ys[3] = sy + s * 0.38f - flap * 0.22f;
        FillScreenPoly(xs, ys, 4, wing);
        // right wing
        xs[0] = sx + s * 0.10f; ys[0] = sy - s * 0.16f;
        xs[1] = sx + s * 0.55f; ys[1] = sy - s * 0.34f + flap * 0.35f;
        xs[2] = sx + s * 1.06f; ys[2] = sy - flap;
        xs[3] = sx + s * 0.44f; ys[3] = sy + s * 0.38f - flap * 0.22f;
        FillScreenPoly(xs, ys, 4, wing);
        // wing edge highlight
        DrawLine((int)(sx - s * 0.55f), (int)(sy - s * 0.34f + flap * 0.35f), (int)(sx - s * 1.06f), (int)(sy - flap), wingHi);
        DrawLine((int)(sx + s * 0.55f), (int)(sy - s * 0.34f + flap * 0.35f), (int)(sx + s * 1.06f), (int)(sy - flap), wingHi);
        // body diamond
        xs[0] = sx; ys[0] = sy - s * 0.54f;
        xs[1] = sx + s * 0.28f; ys[1] = sy - s * 0.05f;
        xs[2] = sx; ys[2] = sy + s * 0.68f;
        xs[3] = sx - s * 0.28f; ys[3] = sy - s * 0.05f;
        FillScreenPoly(xs, ys, 4, body);
        // tail feathers
        DrawLine((int)sx, (int)(sy + s * 0.5f), (int)(sx - s * 0.26f), (int)(sy + s * 0.92f), wingHi);
        DrawLine((int)sx, (int)(sy + s * 0.5f), (int)(sx + s * 0.26f), (int)(sy + s * 0.92f), wingHi);
        // glowing eyes / little lantern heart
        int er = s > 16f ? 2 : 1;
        for (int dy = 0; dy < er; dy++)
            for (int dx = 0; dx < er; dx++)
            {
                PutPx((int)(sx - s * 0.13f) + dx, (int)(sy - s * 0.30f) + dy, eye);
                PutPx((int)(sx + s * 0.09f) + dx, (int)(sy - s * 0.30f) + dy, eye);
            }
        if (s > 10f) PutPx((int)sx, (int)(sy - s * 0.06f), C(255, 94, 121));
    }

    private void DrawTargetBrackets(float sx, float sy, float r, ushort color, float pulse)
    {
        int cx = (int)sx, cy = (int)sy, ri = (int)r + (int)(MathF.Sin(_time * 5f) * 1.5f * pulse);
        int len = Math.Max(3, ri / 4);
        // corners
        DrawLine(cx - ri, cy - ri, cx - ri + len, cy - ri, color); DrawLine(cx - ri, cy - ri, cx - ri, cy - ri + len, color);
        DrawLine(cx + ri, cy - ri, cx + ri - len, cy - ri, color); DrawLine(cx + ri, cy - ri, cx + ri, cy - ri + len, color);
        DrawLine(cx - ri, cy + ri, cx - ri + len, cy + ri, color); DrawLine(cx - ri, cy + ri, cx - ri, cy + ri - len, color);
        DrawLine(cx + ri, cy + ri, cx + ri - len, cy + ri, color); DrawLine(cx + ri, cy + ri, cx + ri, cy + ri - len, color);
    }

    // --------------------------------------------------------------- bullets
    private void DrawBullets()
    {
        for (int i = 0; i < _bullets.Length; i++)
        {
            ref var b = ref _bullets[i];
            if (b.Life <= 0f) continue;
            var c1 = CamTransform(b.X, b.Y, b.Z);
            var c0 = CamTransform(b.Px, b.Py, b.Pz);
            if (c1.Z < 0.7f) continue;
            ProjectCam(c1, out float x1, out float y1);
            float x0, y0;
            if (c0.Z > 0.7f) ProjectCam(c0, out x0, out y0);
            else { x0 = x1 - (x1 - LW * 0.5f) * 0.2f; y0 = y1 - (y1 - LH * 0.5f) * 0.2f; }
            // extend the tracer a little so 20 fps still reads as a streak
            int ex = (int)(x1 + (x1 - x0) * 1.5f), ey = (int)(y1 + (y1 - y0) * 1.5f);
            DrawLine((int)x0, (int)y0, ex, ey, ColOrange);
            DrawLine((int)((x0 + ex) * 0.5f), (int)((y0 + ey) * 0.5f), ex, ey, ColCream);
            PutPx(ex, ey, C(255, 252, 224));
        }
    }

    private void DrawSparks()
    {
        for (int i = 0; i < _sparkCount; i++)
        {
            var s = _sparks[i];
            var c = CamTransform(s.X, s.Y, s.Z);
            if (c.Z < 0.8f) continue;
            ProjectCam(c, out float x, out float y);
            int ix = (int)x, iy = (int)y;
            // fade by switching to a darker orange as life runs out
            ushort col = s.Life < 0.28f ? Darken(s.Color, 0.35f) : s.Color;
            PutPx(ix, iy, col);
            if (s.Size > 1) { PutPx(ix + 1, iy, col); PutPx(ix, iy + 1, col); PutPx(ix + 1, iy + 1, col); }
        }
    }

    private void DrawTrails()
    {
        DrawTrailSet(_trailL, _trailCountL);
        DrawTrailSet(_trailR, _trailCountR);
    }

    private void DrawTrailSet(TrailPt[] pts, int count)
    {
        if (count < 2) return;
        for (int i = 1; i < count; i++)
        {
            var a = CamTransform(pts[i - 1].X, pts[i - 1].Y, pts[i - 1].Z);
            var b = CamTransform(pts[i].X, pts[i].Y, pts[i].Z);
            if (a.Z < 0.6f || b.Z < 0.6f) continue;
            ProjectCam(a, out float ax, out float ay); ProjectCam(b, out float bx, out float by);
            float k = i / (float)(count - 1);
            ushort col = k > 0.65f ? C(240, 224, 182) : k > 0.3f ? C(116, 176, 222) : C(51, 95, 160);
            DrawLine((int)ax, (int)ay, (int)bx, (int)by, col);
        }
    }

    private void DrawSpeedLines()
    {
        if (_boostAmount < 0.15f) return;
        int n = 10 + (int)(_boostAmount * 14f);
        for (int i = 0; i < n; i++)
        {
            float phase = _time * 2.8f + i * 0.618f;
            float k = phase - MathF.Floor(phase);
            float ang = i * 2.399f + 0.4f;
            float r0 = 70f + k * 160f;
            float r1 = r0 + 12f + 14f * _boostAmount;
            float cx = LW * 0.5f, cy = LH * 0.56f;
            float dx = MathF.Cos(ang), dy = MathF.Sin(ang) * 0.62f;
            if (MathF.Sin(ang) > 0.25f) continue; // keep most streaks in the upper sky
            ushort col = (i & 1) == 0 ? C(157, 205, 238) : C(247, 226, 166);
            DrawLine((int)(cx + dx * r0), (int)(cy + dy * r0), (int)(cx + dx * r1), (int)(cy + dy * r1), col);
        }
    }

    // ------------------------------------------------------------------- HUD
    private static readonly string[] s_digits = { "111101101101111", "010110010010111", "111001111100111", "111001111001111", "101101111001001", "111100111001111", "111100111101111", "111001001010010", "111101111101111", "111101111001111" };

    private readonly Dictionary<char, byte[]> _font = BuildPixelFont();

    private static Dictionary<char, byte[]> BuildPixelFont()
    {
        var d = new Dictionary<char, byte[]>();
        void Add(char c, string rows) { var b = new byte[7]; for (int i = 0; i < 7; i++) { byte v = 0; for (int j = 0; j < 5; j++) if (rows[i * 5 + j] == '1') v |= (byte)(1 << (4 - j)); b[i] = v; } d[c] = b; }
        Add('0', "01110100011001110101110011000101110"); Add('1', "00100011000010000100001000010001110");
        Add('2', "01110100010000100010001000100011111"); Add('3', "11110000010000101110000010000111110");
        Add('4', "00010001100101010010111110001000010"); Add('5', "11111100001111000001000011000101110");
        Add('6', "00110010001000011110100011000101110"); Add('7', "11111000010001000100010000100001000");
        Add('8', "01110100011000101110100011000101110"); Add('9', "01110100011000101111000010001001100");
        Add('A', "01110100011000111111100011000110001"); Add('B', "11110100011000111110100011000111110");
        Add('C', "01110100011000010000100001000101110"); Add('D', "11110100011000110001100011000111110");
        Add('E', "11111100001000011110100001000011111"); Add('F', "11111100001000011110100001000010000");
        Add('G', "01110100011000010111100011000101111"); Add('H', "10001100011000111111100011000110001");
        Add('I', "01110001000010000100001000010001110"); Add('J', "00111000100001000010000101001001100");
        Add('K', "10001100101010011000101001001010001"); Add('L', "10000100001000010000100001000011111");
        Add('M', "10001110111010110101100011000110001"); Add('N', "10001100011100110101100111000110001");
        Add('O', "01110100011000110001100011000101110"); Add('P', "11110100011000111110100001000010000");
        Add('Q', "01110100011000110001101011001101101"); Add('R', "11110100011000111110101001001010001");
        Add('S', "01111100001000001110000010000111110"); Add('T', "11111001000010000100001000010000100");
        Add('U', "10001100011000110001100011000101110"); Add('V', "10001100011000110001100010101000100");
        Add('W', "10001100011000110101101011101110001"); Add('X', "10001100010101000100010101000110001");
        Add('Y', "10001100010101000100001000010000100"); Add('Z', "11111000010001000100010001000011111");
        Add(' ', "00000000000000000000000000000000000"); Add(':', "00000001000000000000000100000000000");
        Add('-', "00000000000000011111000000000000000"); Add('.', "00000000000000000000000000110001100");
        Add('/', "00001000100001000100010000100010000"); Add('+', "00000001000100011111000100001000000");
        Add('!', "00100001000010000100001000000000100"); Add('%', "11001110100001000100010000101110011");
        return d;
    }

    private void DrawPixelText(string text, int x, int y, ushort color, ushort shadow, int scale = 1)
    {
        int cx = x;
        for (int i = 0; i < text.Length; i++)
        {
            char ch = char.ToUpperInvariant(text[i]);
            if (ch == ' ') { cx += 4 * scale; continue; }
            if (!_font.TryGetValue(ch, out var glyph)) { cx += 6 * scale; continue; }
            for (int row = 0; row < 7; row++)
            {
                byte bits = glyph[row];
                for (int col = 0; col < 5; col++)
                {
                    if ((bits & (1 << (4 - col))) == 0) continue;
                    int px = cx + col * scale, py = y + row * scale;
                    if (scale == 1) { PutPx(px + 1, py + 1, shadow); PutPx(px, py, color); }
                    else
                    {
                        for (int sy = 0; sy < scale; sy++) for (int sx = 0; sx < scale; sx++) PutPx(px + sx + 1, py + sy + 1, shadow);
                        for (int sy = 0; sy < scale; sy++) for (int sx = 0; sx < scale; sx++) PutPx(px + sx, py + sy, color);
                    }
                }
            }
            cx += 6 * scale;
        }
    }

    private int PixelTextWidth(string s, int scale = 1)
    {
        int w = 0;
        foreach (char c in s) w += (c == ' ' ? 4 : 6) * scale;
        return w;
    }

    private void DrawHud()
    {
        // dark bottom strip under the Chinese LVGL hint label
        FillRect(0, 223, LW, 17, C(6, 18, 42));
        DrawLine(0, 223, LW - 1, 223, C(42, 82, 132));
        // title + score, top-left, on a dark impasto panel so streaks never hurt legibility
        FillRect(5, 5, 132, 25, C(6, 18, 42));
        DrawLine(5, 5, 136, 5, C(52, 96, 148)); DrawLine(5, 29, 136, 29, C(52, 96, 148));
        DrawLine(5, 5, 5, 29, ColGold); DrawLine(136, 5, 136, 29, C(52, 96, 148));
        DrawPixelText("STARRY NIGHT PILOT", 11, 8, ColCream, C(7, 16, 40));
        string score = "SCORE " + _score.ToString("000");
        DrawPixelText(score, 11, 19, _scoreFlash > 0 ? C(255, 252, 224) : ColGold, C(7, 16, 40));
        // little golden star icon before the score
        int sx = 86, sy = 22;
        PutPx(sx, sy, ColGold); PutPx(sx - 2, sy, ColGold); PutPx(sx + 2, sy, ColGold); PutPx(sx, sy - 2, ColGold); PutPx(sx, sy + 2, ColOrange); PutPx(sx - 1, sy - 1, ColCream); PutPx(sx + 1, sy + 1, ColOrange);
        // mode badge (left of the exit button)
        bool manual = IsManualMode;
        string mode = manual ? "MANUAL FLIGHT" : "AUTO PILOT";
        ushort accent = manual ? C(255, 146, 72) : C(111, 220, 235);
        int bw = PixelTextWidth(mode) + 14;
        int bx = 354 - bw, by = 8;
        FillRect(bx, by, bw, 13, C(7, 20, 48));
        DrawLine(bx, by, bx + bw - 1, by, accent); DrawLine(bx, by + 12, bx + bw - 1, by + 12, accent);
        DrawLine(bx, by, bx, by + 12, accent); DrawLine(bx + bw - 1, by, bx + bw - 1, by + 12, accent);
        DrawPixelText(mode, bx + 7, by + 3, accent, C(7, 16, 40));
        // speed readout + boost bar bottom-left, just above the hint strip
        FillRect(5, 208, 96, 13, C(6, 18, 42));
        DrawLine(5, 208, 100, 208, C(42, 82, 132));
        string spd = "SPD " + ((int)MathF.Round(_speed)).ToString("00");
        DrawPixelText(spd, 9, 211, _boostAmount > 0.3f ? C(255, 226, 150) : ColCream, C(7, 16, 40));
        int barX = 52, barY = 213, barW = 44, barH = 5;
        FillRect(barX, barY, barW, barH, C(12, 30, 64));
        int fillW = (int)MathF.Round(barW * Math.Clamp((_speed - 18f) / 30f, 0f, 1f));
        FillRect(barX, barY, fillW, barH, _boostAmount > 0.3f ? ColOrange : ColCyan);
        DrawLine(barX, barY, barX + barW - 1, barY, C(54, 96, 142));
        // tiny AUTOPILOT / MANUAL hint at bottom-right above hint strip
        string hint = manual ? "L-CLICK BOOST  R-CLICK CANNON" : "AUTOPILOT - MOVE MOUSE TO FLY";
        DrawPixelText(hint, LW - 10 - PixelTextWidth(hint), 211, C(166, 190, 214), C(7, 16, 40));
        // pixel reticle follows the pointer in both modes (brighter in manual flight)
        if (_hasPointer)
        {
            int px = (int)(_mx * (LW - 1)), py = (int)(_my * (LH - 1));
            ushort cc = manual ? C(255, 224, 150) : C(160, 220, 236);
            ushort cc2 = manual ? C(255, 250, 226) : C(210, 238, 244);
            int ring = manual ? 7 : 5;
            for (int i = 0; i < 12; i++)
            {
                float a = i * 0.5236f;
                PutPx(px + (int)MathF.Round(MathF.Cos(a) * ring), py + (int)MathF.Round(MathF.Sin(a) * ring), cc);
                if (i % 3 == 0) PutPx(px + (int)MathF.Round(MathF.Cos(a) * (ring - 1)), py + (int)MathF.Round(MathF.Sin(a) * (ring - 1)), cc2);
            }
            // dark outline pixels keep the reticle readable over bright star halos and snow
            for (int i = -1; i <= 1; i++) { PutPx(px + i + 1, py + 1, C(7, 16, 38)); PutPx(px + 1, py + i + 1, C(7, 16, 38)); }
            PutPx(px, py, cc2);
            if (manual)
            {
                DrawLine(px - 11, py, px - 9, py, cc); DrawLine(px + 9, py, px + 11, py, cc);
                DrawLine(px, py - 11, px, py - 9, cc); DrawLine(px, py + 9, px, py + 11, cc);
            }
        }
        if (_muzzleFlash > 0f)
        {
            // tiny flash near the nose region (screen centre-ish)
            int fx = LW / 2, fy = 142;
            for (int i = 0; i < 8; i++)
            {
                float a = i * 0.785f + _time * 30f;
                PutPx(fx + (int)(MathF.Cos(a) * (5 + i % 2 * 3)), fy + (int)(MathF.Sin(a) * (4 + i % 2 * 2)), i % 2 == 0 ? C(255, 248, 208) : ColOrange);
            }
        }
        // score flash ring
        if (_scoreFlash > 0f)
        {
            int a = (int)(_scoreFlash * 8);
            DrawLine(85, 24, 85 - a, 24 - a, ColGold); DrawLine(85, 24, 85 + a, 24 - a, ColCream);
            DrawLine(85, 24, 85 - a, 24 + a, ColCream); DrawLine(85, 24, 85 + a, 24 + a, ColOrange);
        }
    }

    // ----------------------------------------------------------- expand to FB
    private void ExpandToCanvas()
    {
        ushort* lo = _lo;
        ushort* fb = _fb;
        for (int y = 0; y < LH; y++)
        {
            uint* dst = (uint*)(fb + (y * 2) * FW);
            ushort* src = lo + y * LW;
            for (int x = 0; x < LW; x++)
            {
                uint v = src[x];
                dst[x] = v | (v << 16);
            }
            Buffer.MemoryCopy(dst, dst + LW, FW * 2, FW * 2);
        }
    }

    public void Invalidate()
    {
        if (_canvas == null) return;
        lv_obj_invalidate(_canvas);
    }

    // ----------------------------------------------------------- colour utils
    private static ushort Clamp565(ushort c) => c;
    private static ushort Clamp565(int r, int g, int b)
    {
        r = r < 0 ? 0 : r > 255 ? 255 : r; g = g < 0 ? 0 : g > 255 ? 255 : g; b = b < 0 ? 0 : b > 255 ? 255 : b;
        return C(r, g, b);
    }
    private static ushort Lighten(ushort c, float t)
    {
        int r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
        r = (int)(r + (31 - r) * t); g = (int)(g + (63 - g) * t); b = (int)(b + (31 - b) * t);
        return (ushort)((r << 11) | (g << 5) | b);
    }
    private static ushort Darken(ushort c, float t)
    {
        int r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
        r = (int)(r * (1f - t)); g = (int)(g * (1f - t)); b = (int)(b * (1f - t));
        return (ushort)((r << 11) | (g << 5) | b);
    }
    private static ushort Lerp565(ushort a, ushort b, float t)
    {
        if (t <= 0) return a; if (t >= 1) return b;
        int ar = (a >> 11) & 31, ag = (a >> 5) & 63, ab = a & 31;
        int br = (b >> 11) & 31, bg = (b >> 5) & 63, bb = b & 31;
        int r = (int)(ar + (br - ar) * t), g = (int)(ag + (bg - ag) * t), bl = (int)(ab + (bb - ab) * t);
        return (ushort)((r << 11) | (g << 5) | bl);
    }
}
