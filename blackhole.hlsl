cbuffer Params : register(b0) {
    float2 Resolution;
    float2 Offset;
    float2 CellSize;
    float  Time;
    float  Intensity;
    float  CloseProgress;
    float3 _pad;
};

Texture2D<float2> GridTex : register(t0);

struct VSOut {
    float4 pos : SV_Position;
};

VSOut VSMain(uint id : SV_VertexID) {
    VSOut o;
    float2 uv = float2((id << 1) & 2, id & 2);
    o.pos = float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    return o;
}

float hash21(float2 p) {
    p = frac(p * float2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return frac(p.x * p.y);
}

float noise2(float2 p) {
    float2 i = floor(p);
    float2 f = frac(p);
    float2 u = f * f * (3.0 - 2.0 * f);
    float a = hash21(i);
    float b = hash21(i + float2(1.0, 0.0));
    float c = hash21(i + float2(0.0, 1.0));
    float d = hash21(i + float2(1.0, 1.0));
    return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

float fbm(float2 p) {
    float v = 0.0;
    float a = 0.5;
    float2x2 rot = float2x2(0.80, -0.60, 0.60, 0.80);
    [unroll]
    for (int i = 0; i < 4; i++) {
        v += a * noise2(p);
        p = mul(rot, p) * 2.05;
        a *= 0.5;
    }
    return v;
}

float2 rot2(float2 v, float a) {
    float s = sin(a), c = cos(a);
    return float2(c * v.x - s * v.y, s * v.x + c * v.y);
}

float diskPattern(float2 p, float r, float theta, float t) {
    float logR = log(max(r, 0.012));
    float2 dir = p / max(r, 0.0001);

    float s1 = sin(theta * 2.0 - 7.0 * logR - t * 1.15);
    float s2 = sin(theta * 3.0 - 11.0 * logR - t * 1.70 + 1.3);
    float spirals = 0.52 + 0.28 * s1 + 0.20 * s2;

    float2 swirledDir = rot2(dir, 3.2 * logR - t * 0.45);
    float2 np = swirledDir * (1.8 + r * 4.5) + float2(logR * 1.6 - t * 0.12, t * 0.10);
    float detail = fbm(np);

    float rings = 0.70 + 0.30 * sin(r * 52.0 - t * 1.2 + detail * 2.2);
    float trail = exp(-max(0.0, r - 0.115) * 3.15) * smoothstep(0.95, 0.12, r);
    float innerCore = exp(-pow((r - 0.125) / 0.034, 2.0)) * 1.35;

    return (spirals * (0.45 + 0.85 * detail) * rings * trail) + innerCore;
}

float evalBlackHole(float2 pixelPos, float t) {
    float2 uv = (pixelPos - 0.5 * Resolution) / Resolution.y;
    uv.y += 0.02;

    // Secuencia de apertura al iniciar (0.0s .. 1.35s): chispa central -> "pum" -> consumo estable
    float openDuration = 1.35;
    float p = saturate(t / openDuration);

    // Fase 1 (0..0.32): punto blanco comprimido en el centro
    float sparkFade = 1.0 - smoothstep(0.28, 0.48, p);
    float spark = exp(-dot(uv, uv) * (1400.0 - 900.0 * saturate(p / 0.32))) * (0.65 + 0.75 * saturate(p / 0.32)) * sparkFade;

    // Fase 2 (0.30..1.0): expansion rapida con pequeno rebote ("pum")
    float u = saturate((p - 0.30) / 0.70);
    float inv = 1.0 - u;
    float easeBounce = 1.0 - inv * inv * inv * (1.0 - 2.6 * u);
    float holeScale = max(0.05, lerp(0.05, 1.0, easeBounce));

    // Onda expansiva blanca que barre hacia afuera y se disuelve antes de tocar bordes
    float rawR = length(uv);
    float wavePhase = saturate((p - 0.32) / 0.50);
    float waveR = lerp(0.02, 0.28, 1.0 - pow(1.0 - wavePhase, 2.2));
    float waveMask = sin(wavePhase * 3.14159265) * (1.0 - smoothstep(0.40, 0.92, wavePhase));
    float shockwave = exp(-pow((rawR - waveR) / 0.018, 2.0)) * waveMask * smoothstep(0.30, 0.12, rawR) * 1.25;

    // Secuencia de cierre (CloseProgress 0..1): se contrae hacia el centro y desaparece con un "pop"
    float cp = saturate(CloseProgress);
    float closeActive = step(0.001, cp);
    float shrinkT = saturate(cp / 0.68);
    float shrinkScale = lerp(1.0, max(0.04, 1.0 - pow(shrinkT, 2.0)), closeActive);
    float corePinch = exp(-dot(uv, uv) * (500.0 + 1400.0 * shrinkT))
                    * smoothstep(0.30, 0.64, cp) * (1.0 - smoothstep(0.68, 0.84, cp)) * 1.75 * closeActive;
    float popP = saturate((cp - 0.64) / 0.30);
    float popR = lerp(0.01, 0.15, 1.0 - pow(1.0 - popP, 2.0));
    float popRing = exp(-pow((rawR - popR) / 0.014, 2.0)) * sin(popP * 3.14159265) * 1.50 * closeActive;

    // Escalamos las coordenadas alrededor del centro durante apertura y cierre
    uv /= (holeScale * shrinkScale);

    float r = length(uv);
    float R_bh = 0.112;

    // Asimetria Doppler sutil solo en el disco interno (sin apagar el lado derecho)
    float doppler = 0.88 + 0.14 * (-uv.x / max(r, 0.001));

    float2 diskUV = float2(uv.x, uv.y * 4.10);
    float dr = length(diskUV);
    float dtheta = atan2(diskUV.y, diskUV.x);

    float disk = diskPattern(diskUV, dr, dtheta, t);
    float frontMask = smoothstep(-0.015, 0.018, uv.y);
    float horizonOcc = smoothstep(R_bh - 0.004, R_bh + 0.004, r);
    float diskVis = max(frontMask, horizonOcc);
    float primaryDisk = disk * diskVis * smoothstep(R_bh * 0.72, R_bh * 1.06, dr);

    float2 uvDir = uv / max(r, 0.0001);
    float arcProfile = exp(-abs(r - (R_bh + 0.012)) * 42.0);
    float arcTopBottom = smoothstep(0.10, 0.75, abs(uvDir.y));
    float2 arcSample = rot2(uvDir, -t * 0.75) * (2.2 + r * 12.0);
    float arcNoise = 0.68 + 0.52 * fbm(arcSample);
    float lensedArc = arcProfile * arcTopBottom * arcNoise * horizonOcc * 0.95;

    float photonRing = exp(-abs(r - (R_bh + 0.002)) * 220.0) * 1.35;
    photonRing *= (1.0 - 0.65 * saturate(primaryDisk) * frontMask);

    // Estela espiral simetrica que gira y se esparce hacia afuera hasta desvanecerse
    float2 wakeUV = float2(uv.x * 0.78, uv.y * 1.50);
    float wakeR = length(wakeUV);
    float2 wakeDir = wakeUV / max(wakeR, 0.0001);
    float wakeTheta = atan2(wakeUV.y, wakeUV.x);
    float spiralA = 0.5 + 0.5 * sin(wakeTheta * 2.0 - 6.5 * wakeR + t * 1.35);
    float spiralB = 0.5 + 0.5 * sin(wakeTheta * 3.0 - 9.0 * wakeR + t * 1.95 + 1.1);
    float wakeSwirl = 0.25 + 0.55 * spiralA + 0.35 * spiralB;
    float2 wakeSample = rot2(wakeDir, 3.2 * wakeR - t * 0.65) * (1.6 + wakeR * 3.8);
    float wakeNoise = 0.40 + 0.85 * fbm(wakeSample);
    float wake = wakeSwirl * wakeNoise * exp(-max(0.0, wakeR - R_bh) * 3.6)
                 * smoothstep(0.68, 0.13, wakeR) * horizonOcc * 0.42;

    float bodyAppear = smoothstep(0.28, 0.46, p) * (1.0 - closeActive * smoothstep(0.56, 0.72, cp));
    float lum = ((primaryDisk + lensedArc) * doppler + wake + photonRing) * bodyAppear + spark + shockwave + corePinch + popRing;
    lum *= Intensity;
    return pow(saturate(lum / (1.0 + 0.35 * lum)), 1.02);
}

// Pase 1: evalua solo la rejilla recortada
float2 PSGrid(VSOut input) : SV_Target {
    float tStepped = floor(Time * 12.0) / 12.0;
    float2 localCell = floor(input.pos.xy);
    float2 cellCenter = Offset + (localCell + 0.5) * CellSize;
    float2 globalCell = floor(cellCenter / CellSize);

    float lum = evalBlackHole(cellCenter, tStepped);
    float cellRand = hash21(globalCell + floor(tStepped * 12.0) * 0.13);
    return float2(lum, cellRand);
}

float sampleGlyph(int idx, int gx, int gy) {
    if (idx <= 0 || gx < 0 || gx >= 5 || gy < 0 || gy >= 7) return 0.0;

    static const uint2 kFont[12] = {
        uint2(0, 0),
        uint2(0, (4u << 10)),
        uint2(0, 6u | (6u << 5) | (8u << 10)),
        uint2((4u << 10), (4u << 5)),
        uint2((14u << 15), 0),
        uint2((31u << 10), 31u),
        uint2((4u << 5) | (4u << 10) | (31u << 15), 4u | (4u << 5)),
        uint2((21u << 5) | (14u << 10) | (31u << 15), 14u | (21u << 5)),
        uint2(14u | (17u << 5) | (2u << 10) | (4u << 15), 4u | (4u << 10)),
        uint2(25u | (26u << 5) | (4u << 10) | (4u << 15), 4u | (11u << 5) | (19u << 10)),
        uint2(10u | (10u << 5) | (31u << 10) | (10u << 15), 31u | (10u << 5) | (10u << 10)),
        uint2(14u | (17u << 5) | (23u << 10) | (21u << 15), 23u | (16u << 5) | (14u << 10))
    };

    uint2 g = kFont[clamp(idx, 0, 11)];
    uint bits = (gy < 4) ? ((g.x >> (gy * 5)) & 31u) : ((g.y >> ((gy - 4) * 5)) & 31u);
    return ((bits >> (4 - gx)) & 1u) ? 1.0 : 0.0;
}

// Pase 2: dibuja solo la ventana recortada leyendo 1 texel por celda
float4 PSMain(VSOut input) : SV_Target {
    int2 cellIdx = (int2)floor(input.pos.xy / CellSize);
    float2 cellPos = input.pos.xy - (float2)cellIdx * CellSize;

    float2 data = GridTex.Load(int3(cellIdx, 0));
    float lum = data.x;
    float cellRand = data.y;

    if (lum < 0.075) {
        if (lum < 0.014 || cellRand > lum * 13.5) {
            return float4(0.0, 0.0, 0.0, 1.0);
        }
    }

    int glyphIdx = clamp((int)floor(lum * 11.99), 1, 11);
    int gx = (int)floor((cellPos.x - 1.0) * 0.5);
    int gy = (int)floor((cellPos.y - 2.0) * 0.5);

    float mask = sampleGlyph(glyphIdx, gx, gy);
    float tone = saturate(0.06 + 0.98 * pow(lum, 0.92));
    float finalCol = mask * tone;

    return float4(finalCol, finalCol, finalCol, 1.0);
}
