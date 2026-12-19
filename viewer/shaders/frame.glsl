// What every pass shares. Positions are relative to the eye: the geometry keeps its precision far from the origin.
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference2 : require
#extension GL_EXT_scalar_block_layout : require
#extension GL_EXT_shader_explicit_arithmetic_types_int64 : require

struct Glass {
    vec4 rect;      // x, y, width, height in pixels
    vec4 shape;     // corner radius, blur (0 to 1), refraction in pixels, opacity
    vec4 tint;      // rgb and strength
};
struct Line {
    vec4 ends;      // x0, y0, x1, y1 in pixels
    vec4 depths;    // view depth of both ends, width, dash
    vec4 colour;
};
struct Node {
    vec3 origin;    // lowest corner, relative to the eye
    float spacing;
    vec3 extent;
    float fade;     // 0 when it just arrived, 1 once settled
    uvec2 points;   // address of its points
    uint count;
    uint finer;     // 4 bits per octant: how much closer than `spacing` the points are there, in half octaves
    uint depth;
    uint flags;     // 1: the octants of the cube are its children
    vec2 unused;
};
struct Batch {
    uint node, first, count, unused;
};
struct Point {
    uint xy, zi, rgbc, extra;
};

layout(buffer_reference, scalar, buffer_reference_align = 16) readonly buffer Points { Point at[]; };
layout(buffer_reference, scalar, buffer_reference_align = 16) readonly buffer Nodes { Node at[]; };
layout(buffer_reference, scalar, buffer_reference_align = 16) readonly buffer Batches { Batch at[]; };
layout(buffer_reference, scalar, buffer_reference_align = 16) readonly buffer Glasses { Glass at[]; };
layout(buffer_reference, scalar, buffer_reference_align = 16) readonly buffer Lines { Line at[]; };
layout(buffer_reference, scalar, buffer_reference_align = 16) readonly buffer Words { uint at[]; };
layout(buffer_reference, scalar, buffer_reference_align = 16) buffer Depths { uint at[]; };
layout(buffer_reference, scalar, buffer_reference_align = 16) buffer Sums { uint at[]; };  // four for each pixel: red, green, blue, weight
layout(buffer_reference, scalar, buffer_reference_align = 16) buffer Pixels { uint at[]; };
layout(buffer_reference, scalar, buffer_reference_align = 16) buffer Readback { uint at[]; };

layout(buffer_reference, scalar, buffer_reference_align = 16) readonly buffer Frame {
    mat4 viewProj;       // jittered
    mat4 steadyProj;     // without the jitter
    mat4 previousProj;   // from this eye to the previous frame, without its jitter
    mat4 toWorld;        // from the steady clip space to the directions of the world
    vec4 skyTop, skyHorizon, skyGround, accent;   // linear colours
    vec2 size;           // of the passes: less than the window when it must go fast
    vec2 shown;          // of the window
    vec2 jitter;
    vec2 pointer;        // pixels, for the read-back of the depth
    float focal;         // pixels per unit at a distance of one
    float time;
    uint modeA, modeB;   // colourings before and behind the wave
    vec4 wave;           // centre, radius (negative: modeB everywhere)
    vec4 reveal;         // centre, radius
    float waveWidth, revealWidth, revealLift, scatter;
    float elevationLow, elevationHigh, sliceLow, sliceHigh;    // relative to the eye
    float intensityLow, intensityHigh, gamma, saturation;
    float pointScale, shade, fog, history;
    float focusDistance, aperture, bloom, vignette;
    vec4 hover;          // a ring on the ground: centre, radius (0: none)
    float hoverPulse, sceneScale;
    uint glassCount, lineCount, palette, stars;
    uint visible[8];     // one bit for each class
    Nodes nodes;
    Batches batches;
    Glasses glasses;
    Lines lines;
    Words palettes;      // 8 palettes of 256 colours, then 256 colours of classes
    Depths depths;
    Sums sums;
    Pixels pixels;
    Readback readback;
};

const uint FAR = 0xFFFFFFFFu;

vec3 unpackColour(uint c) { return vec3(c & 255u, (c >> 8) & 255u, (c >> 16) & 255u) / 255.0; }
float luminance(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }
uint hash(uint x) {
    x = (x ^ 61u) ^ (x >> 16);
    x *= 9u;
    x ^= x >> 4;
    x *= 0x27d4eb2du;
    return x ^ (x >> 15);
}
float random(uint x) { return float(hash(x) & 0xFFFFFFu) / 16777216.0; }
