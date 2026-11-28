#version 330 core
in vec3 FragPos;
in vec3 Normal;
in vec2 UV;
flat in int Surface;

out vec4 FragColor;

uniform vec3 viewPos;
uniform vec3 lampPositions[16];
uniform vec3 lampColors[16];
uniform int  lampCount;
uniform float time;
uniform float flicker;      // 0..1 per-lamp flicker strength (low-fear element)
uniform vec3 fogColor;
uniform float fogDensity;

// --- hash / value noise: all texture detail generated at runtime ---
float hash21(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453123); }
float noise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash21(i), hash21(i + vec2(1,0)), u.x),
               mix(hash21(i + vec2(0,1)), hash21(i + vec2(1,1)), u.x), u.y);
}
float fbm(vec2 p) {
    float v = 0.0, a = 0.5;
    for (int i = 0; i < 4; ++i) { v += a * noise(p); p *= 2.0; a *= 0.5; }
    return v;
}

void main()
{
    vec3 N = normalize(Normal);
    vec3 base;
    int s = Surface;

    if (s == 0) {
        // Carpet: brownish, mottled with value noise + a faint grid of dirt.
        float n = fbm(UV * 3.0);
        float grid = smoothstep(0.93, 1.0, max(fract(UV.x * 2.0), fract(UV.y * 2.0)));
        base = mix(vec3(0.30, 0.24, 0.18), vec3(0.42, 0.34, 0.25), n);
        base = mix(base, vec3(0.16, 0.13, 0.11), grid * 0.45);
    } else if (s == 1) {
        // Wallpaper: sickly yellow-green with vertical stripes and grime.
        float stripes = 0.5 + 0.5 * sin(UV.x * 6.2831853 * 1.2);
        float stain = fbm(UV * 1.7 + 3.0);
        base = mix(vec3(0.60, 0.58, 0.40), vec3(0.52, 0.50, 0.33), stripes);
        base = mix(base, vec3(0.25, 0.27, 0.18), smoothstep(0.55, 0.95, stain) * 0.6);
        // faint repeating blotches -> the "same pattern everywhere" dread
        float repeat = step(0.985, hash21(floor(UV * 0.5)));
        base = mix(base, vec3(0.18, 0.20, 0.12), repeat * 0.35);
    } else {
        // Ceiling: off-white acoustic tiles with dark seams.
        float seam = step(0.94, max(fract(UV.x * 1.0), fract(UV.y * 1.0)));
        float n = noise(UV * 8.0);
        base = vec3(0.70, 0.70, 0.66) - seam * 0.35 - n * 0.06;
    }

    // --- lighting: ambient + point lights with distance attenuation ---
    vec3 result = base * 0.10;
    for (int i = 0; i < lampCount; ++i) {
        vec3 toLight = lampPositions[i] - FragPos;
        float distanceSquared = dot(toLight, toLight);
        float dist = sqrt(distanceSquared);
        vec3 L = toLight / max(dist, 0.0001);
        float diff = max(dot(N, L), 0.0);
        float atten = 1.0 / (1.0 + 0.12 * dist + 0.030 * distanceSquared);
        float localLight = 1.0 - smoothstep(5.0, 11.0, dist);
        float fl = 1.0 - flicker * (0.5 + 0.5 * sin(time * (7.0 + float(i) * 1.3) + float(i) * 2.1))
                   * step(0.7, hash21(vec2(float(i), floor(time * 3.0))));
        result += lampColors[i] * (diff * 0.9 + 0.15) * atten * fl * base * localLight * 2.2;

        if (s == 2) {
            vec2 offset = abs(toLight.xz);
            float panel = (1.0 - smoothstep(0.79, 0.82, offset.x))
                        * (1.0 - smoothstep(0.23, 0.26, offset.y));
            float housing = (1.0 - smoothstep(0.88, 0.91, offset.x))
                          * (1.0 - smoothstep(0.32, 0.35, offset.y));
            result = mix(result, vec3(0.10, 0.10, 0.08), housing);
            result += lampColors[i] * (panel * 1.35 + exp(-distanceSquared * 1.6) * 0.16) * fl;
        }
    }

    // --- exponential-squared fog: the endless, hazy distance ---
    float dist = length(viewPos - FragPos);
    float opticalDepth = dist * fogDensity;
    float fogFactor = 1.0 - exp(-opticalDepth * opticalDepth);
    FragColor = vec4(mix(result, fogColor, fogFactor), 1.0);
}
