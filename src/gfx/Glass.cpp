#include "gfx/Glass.h"

#include <glad/gl.h>

#include "imgui.h"
#include "imgui_impl_opengl3.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace glass {
namespace {

// ---------------------------------------------------------------------------
// Shaders
// ---------------------------------------------------------------------------

const char* kFullscreenVS = R"GLSL(
#version 330 core
out vec2 v_uv;
void main()
{
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    v_uv = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)GLSL";

const char* kDownFS = R"GLSL(
#version 330 core
in vec2 v_uv;
out vec4 o;
uniform sampler2D u_tex;
uniform vec2 u_texel;     // 1 / source size
uniform float u_offset;
void main()
{
    vec2 hp = u_texel * 0.5 * u_offset;
    vec4 sum = texture(u_tex, v_uv) * 4.0;
    sum += texture(u_tex, v_uv - hp);
    sum += texture(u_tex, v_uv + hp);
    sum += texture(u_tex, v_uv + vec2(hp.x, -hp.y));
    sum += texture(u_tex, v_uv - vec2(hp.x, -hp.y));
    o = sum * 0.125;
}
)GLSL";

const char* kUpFS = R"GLSL(
#version 330 core
in vec2 v_uv;
out vec4 o;
uniform sampler2D u_tex;
uniform vec2 u_texel;     // 1 / source size
uniform float u_offset;
void main()
{
    vec2 hp = u_texel * 0.5 * u_offset;
    vec4 sum = texture(u_tex, v_uv + vec2(-hp.x * 2.0, 0.0));
    sum += texture(u_tex, v_uv + vec2(-hp.x, hp.y)) * 2.0;
    sum += texture(u_tex, v_uv + vec2(0.0, hp.y * 2.0));
    sum += texture(u_tex, v_uv + vec2(hp.x, hp.y)) * 2.0;
    sum += texture(u_tex, v_uv + vec2(hp.x * 2.0, 0.0));
    sum += texture(u_tex, v_uv + vec2(hp.x, -hp.y)) * 2.0;
    sum += texture(u_tex, v_uv + vec2(0.0, -hp.y * 2.0));
    sum += texture(u_tex, v_uv + vec2(-hp.x, -hp.y)) * 2.0;
    o = sum / 12.0;
}
)GLSL";

// Animated wallpaper: soft gradient + drifting colour blobs + a tiled pattern of
// paw prints, pug heads and bones (everything in pugs!).
const char* kBackgroundFS = R"GLSL(
#version 330 core
out vec4 o;
uniform vec2  u_res;
uniform float u_time;
uniform float u_px;
uniform vec3  u_top;
uniform vec3  u_bottom;
uniform vec3  u_blob[4];
uniform vec4  u_pattern;
uniform float u_dark;

float hash12(vec2 p)
{
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}
vec2 hash22(vec2 p)
{
    vec3 p3 = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.xx + p3.yz) * p3.zy);
}
mat2 rot(float a) { float c = cos(a), s = sin(a); return mat2(c, s, -s, c); }
float sdEllipse(vec2 p, vec2 r)
{
    float k0 = length(p / r);
    float k1 = length(p / (r * r));
    return k0 * (k0 - 1.0) / max(k1, 1e-5);
}
float sdBox(vec2 p, vec2 b)
{
    vec2 d = abs(p) - b;
    return length(max(d, 0.0)) + min(max(d.x, d.y), 0.0);
}
float paw(vec2 p)
{
    float d = sdEllipse(p - vec2(0.0, -0.17), vec2(0.30, 0.25));
    d = min(d, sdEllipse(p - vec2(-0.35, 0.10), vec2(0.115, 0.15)));
    d = min(d, sdEllipse(p - vec2(-0.13, 0.32), vec2(0.115, 0.15)));
    d = min(d, sdEllipse(p - vec2( 0.13, 0.32), vec2(0.115, 0.15)));
    d = min(d, sdEllipse(p - vec2( 0.35, 0.10), vec2(0.115, 0.15)));
    return d;
}
float pugHead(vec2 p)
{
    float d = sdEllipse(p - vec2(0.0, -0.02), vec2(0.42, 0.35));
    d = min(d, sdEllipse(rot(-0.65) * (p - vec2(-0.37, 0.24)), vec2(0.17, 0.10)));
    d = min(d, sdEllipse(rot( 0.65) * (p - vec2( 0.37, 0.24)), vec2(0.17, 0.10)));
    float eyes = min(length(p - vec2(-0.16, 0.05)) - 0.075, length(p - vec2(0.16, 0.05)) - 0.075);
    d = max(d, -eyes);
    float nose = sdEllipse(p - vec2(0.0, -0.13), vec2(0.10, 0.065));
    d = max(d, -nose);
    return d;
}
float bone(vec2 p)
{
    vec2 a = abs(p);
    float d = sdBox(p, vec2(0.25, 0.055)) - 0.015;
    d = min(d, length(a - vec2(0.27, 0.075)) - 0.085);
    return d;
}

void main()
{
    vec2 frag = gl_FragCoord.xy;
    vec2 uv = frag / u_res;
    float aspect = u_res.x / max(u_res.y, 1.0);

    vec3 col = mix(u_bottom, u_top, smoothstep(0.0, 1.0, uv.y));

    vec2 q = vec2(uv.x * aspect, uv.y);
    float t = u_time;
    vec2 c[4];
    c[0] = vec2((0.22 + 0.16 * sin(t * 0.110)) * aspect, 0.78 + 0.14 * cos(t * 0.130));
    c[1] = vec2((0.82 + 0.13 * cos(t * 0.090 + 1.0)) * aspect, 0.28 + 0.17 * sin(t * 0.120 + 2.0));
    c[2] = vec2((0.55 + 0.22 * sin(t * 0.070 + 4.0)) * aspect, 0.52 + 0.24 * cos(t * 0.080 + 0.5));
    c[3] = vec2((0.12 + 0.10 * cos(t * 0.100 + 3.0)) * aspect, 0.14 + 0.11 * sin(t * 0.140 + 1.5));
    float rad[4] = float[4](0.55, 0.50, 0.42, 0.45);
    for (int i = 0; i < 4; i++)
    {
        vec2 dv = q - c[i];
        float w = exp(-dot(dv, dv) / (rad[i] * rad[i]));
        vec3 light = mix(col, u_blob[i], w * 0.80);
        vec3 dark  = col + u_blob[i] * w * 0.55;
        col = mix(light, dark, u_dark);
    }

    // Slowly drifting pattern of paws, pug heads and bones.
    float cell = 104.0 * u_px;
    vec2 pp = frag + vec2(t * 4.0, t * 2.6) * u_px;
    vec2 g = pp / cell;
    g.x += mod(floor(g.y), 2.0) * 0.5;
    vec2 id = floor(g);
    vec2 f = fract(g) - 0.5;
    float h  = hash12(id);
    float h2 = hash12(id + 17.31);
    float sc = 0.50 + 0.22 * hash12(id + 3.7);
    vec2 jitter = (hash22(id) - 0.5) * 0.22;
    vec2 lp = rot((h2 - 0.5) * 1.3) * (f - jitter) / sc;
    float d = (h < 0.60) ? paw(lp) : ((h < 0.88) ? pugHead(lp) : bone(lp));
    float dpx = d * cell * sc;
    float a = (1.0 - smoothstep(-0.8, 0.8, dpx)) * u_pattern.a;
    col = mix(col, u_pattern.rgb, a);

    // Soft light sweep, vignette and grain.
    float sweep = sin((uv.x * 0.8 + uv.y * 0.6) * 3.0 - t * 0.15) * 0.5 + 0.5;
    col += vec3(0.025) * sweep * (1.0 - u_dark * 0.6);
    vec2 vv = uv - 0.5;
    col *= 1.0 - 0.28 * pow(length(vv) * 1.25, 2.4);
    col += (hash12(frag + fract(t) * 91.7) - 0.5) * 0.012;

    o = vec4(clamp(col, 0.0, 1.0), 1.0);
}
)GLSL";

const char* kPanelVS = R"GLSL(
#version 330 core
uniform vec4 u_quad;   // NDC x0, y0, x1, y1
void main()
{
    vec2 c = vec2(float(gl_VertexID & 1), float((gl_VertexID >> 1) & 1));
    gl_Position = vec4(mix(u_quad.xy, u_quad.zw, c), 0.0, 1.0);
}
)GLSL";

const char* kPanelFS = R"GLSL(
#version 330 core
out vec4 o;
uniform sampler2D u_scene;
uniform sampler2D u_blur;
uniform vec2  u_fb;
uniform vec4  u_rect;        // framebuffer px, GL orientation: x0, y0, x1, y1
uniform float u_radius;
uniform float u_rim;
uniform float u_refract;
uniform float u_frost;
uniform vec4  u_tint;
uniform float u_highlight;
uniform float u_shadow;
uniform float u_shadowSize;
uniform float u_alpha;
uniform float u_chroma;
uniform vec4  u_glow;
uniform float u_px;

float sdRoundBox(vec2 p, vec2 b, float r)
{
    vec2 q = abs(p) - b + vec2(r);
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}
float hash12(vec2 p)
{
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}
vec3 sampleSplit(sampler2D t, vec2 uv, vec2 dir)
{
    return vec3(texture(t, uv + dir).r, texture(t, uv).g, texture(t, uv - dir).b);
}

void main()
{
    vec2 px = gl_FragCoord.xy;
    vec2 c  = 0.5 * (u_rect.xy + u_rect.zw);
    vec2 hb = 0.5 * (u_rect.zw - u_rect.xy);
    float r = min(u_radius, min(hb.x, hb.y));
    vec2 p  = px - c;
    float d = sdRoundBox(p, hb, r);

    float shadowA = 0.0;
    if (u_shadow > 0.0)
    {
        float ds = sdRoundBox(p + vec2(0.0, u_shadowSize * 0.35), hb, r);
        shadowA = u_shadow * (1.0 - smoothstep(-u_shadowSize * 0.5, u_shadowSize, ds));
    }
    float cover = clamp(0.5 - d, 0.0, 1.0);
    if (cover <= 0.0 && shadowA <= 0.002)
        discard;

    // Outward surface normal of the rounded box.
    vec2 q = abs(p) - hb + vec2(r);
    vec2 n;
    if (q.x > 0.0 && q.y > 0.0) n = normalize(q) * sign(p);
    else n = (q.x > q.y) ? vec2(sign(p.x), 0.0) : vec2(0.0, sign(p.y));

    float depth = max(-d, 0.0);
    float rim = max(u_rim, 1.0);
    float t = clamp(depth / rim, 0.0, 1.0);
    float bend = (1.0 - t) * (1.0 - t) * (1.0 - t * 0.35);

    // Lensing: near the rim the glass bends the light and pulls in what is
    // around the panel; the flat middle magnifies very slightly (not at all for
    // glass without refraction, e.g. the frosted sheet behind dialogs).
    float lens = clamp(u_refract / (24.0 * u_px), 0.0, 1.0);
    vec2 off = n * bend * u_refract - p * 0.035 * (1.0 - bend) * lens;
    vec2 uv = (px + off) / u_fb;
    vec2 ca = n * bend * u_chroma / u_fb;

    vec3 sharp = sampleSplit(u_scene, uv, ca);
    vec3 soft  = sampleSplit(u_blur, uv, ca * 1.6);
    // The thick rim is clearer than the frosted middle, so the bent background shows there.
    float frost = u_frost * mix(0.25, 1.0, smoothstep(0.0, 0.85, t));
    vec3 col = mix(sharp, soft, frost);

    col = mix(col, u_tint.rgb, u_tint.a);

    // Light comes from the top-left: brighter sheen near the top.
    float vy = clamp((p.y + hb.y) / max(2.0 * hb.y, 1.0), 0.0, 1.0);
    col += vec3(0.05) * smoothstep(0.45, 1.0, vy) * u_highlight;

    vec2 L = normalize(vec2(-0.55, 0.83));
    float rimMask = 1.0 - smoothstep(0.0, rim * 0.55, depth);
    float lit  = pow(max(dot(n, L), 0.0), 2.0);
    float back = pow(max(dot(n, -L), 0.0), 2.0) * 0.55;
    float edge = 1.0 - smoothstep(0.0, 1.4 * u_px, abs(depth - 0.7 * u_px));
    col += u_highlight * (rimMask * (lit + back) * 0.30 + edge * (0.08 + 0.42 * max(lit, back)));

    col = mix(col, u_glow.rgb, u_glow.a * (0.35 + 0.65 * rimMask));
    col += (hash12(px) - 0.5) * 0.010;

    float a  = cover * u_alpha;
    float sa = shadowA * (1.0 - cover) * u_alpha;
    o = vec4(clamp(col, 0.0, 1.0) * a, a + sa);
}
)GLSL";

// ---------------------------------------------------------------------------

struct Fbo
{
    GLuint fbo = 0, tex = 0;
    int    w = 0, h = 0;
};

struct PanelUniforms
{
    GLint quad, scene, blur, fb, rect, radius, rim, refract, frost, tint, highlight;
    GLint shadow, shadowSize, alpha, chroma, glow, px;
};

struct PanelCmd
{
    float    x0, y0, x1, y1;
    float    rounding;
    Material m;
};

struct State
{
    bool   ok = false;
    GLuint vao = 0;
    GLuint progBg = 0, progDown = 0, progUp = 0, progPanel = 0;
    GLint  bgRes = -1, bgTime = -1, bgPx = -1, bgTop = -1, bgBottom = -1, bgBlob = -1, bgPattern = -1, bgDark = -1;
    GLint  downTex = -1, downTexel = -1, downOffset = -1;
    GLint  upTex = -1, upTexel = -1, upOffset = -1;
    PanelUniforms pu{};

    Fbo    scene;
    Fbo    levels[5];
    int    levelCount = 4;

    int    fbW = 0, fbH = 0;
    float  uiScale = 1.0f;
    ImVec2 displayPos = ImVec2(0, 0);
    ImVec2 fbScale = ImVec2(1, 1);

    // cache: skip re-rendering the wallpaper when nothing changed
    bool   dirty = true;
    float  lastTime = -1.0f;
    float  lastScale = 0.0f;
    unsigned lastBackdropHash = 0;
};

State G;

GLuint Compile(GLenum type, const char* src, const char* name)
{
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok)
    {
        char log[2048] = {};
        glGetShaderInfoLog(s, sizeof(log), nullptr, log);
        std::fprintf(stderr, "[BluePug] shader '%s' failed to compile:\n%s\n", name, log);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

GLuint Link(const char* vs, const char* fs, const char* name)
{
    GLuint v = Compile(GL_VERTEX_SHADER, vs, name);
    GLuint f = Compile(GL_FRAGMENT_SHADER, fs, name);
    if (!v || !f)
    {
        if (v) glDeleteShader(v);
        if (f) glDeleteShader(f);
        return 0;
    }
    GLuint p = glCreateProgram();
    glAttachShader(p, v);
    glAttachShader(p, f);
    glLinkProgram(p);
    glDeleteShader(v);
    glDeleteShader(f);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok)
    {
        char log[2048] = {};
        glGetProgramInfoLog(p, sizeof(log), nullptr, log);
        std::fprintf(stderr, "[BluePug] program '%s' failed to link:\n%s\n", name, log);
        glDeleteProgram(p);
        return 0;
    }
    return p;
}

void DestroyFbo(Fbo& f)
{
    if (f.fbo) glDeleteFramebuffers(1, &f.fbo);
    if (f.tex) glDeleteTextures(1, &f.tex);
    f = Fbo{};
}

bool EnsureFbo(Fbo& f, int w, int h)
{
    w = w < 1 ? 1 : w;
    h = h < 1 ? 1 : h;
    if (f.fbo && f.w == w && f.h == h)
        return true;
    DestroyFbo(f);
    glGenTextures(1, &f.tex);
    glBindTexture(GL_TEXTURE_2D, f.tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glGenFramebuffers(1, &f.fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, f.fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, f.tex, 0);
    bool complete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    f.w = w;
    f.h = h;
    if (!complete)
        std::fprintf(stderr, "[BluePug] framebuffer %dx%d incomplete\n", w, h);
    return complete;
}

void SetupFullscreenState()
{
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glBindVertexArray(G.vao);
    glActiveTexture(GL_TEXTURE0);
}

void RunBlur()
{
    const Fbo* src = &G.scene;
    // Down passes
    glUseProgram(G.progDown);
    glUniform1i(G.downTex, 0);
    for (int i = 0; i < G.levelCount; i++)
    {
        Fbo& dst = G.levels[i];
        glBindFramebuffer(GL_FRAMEBUFFER, dst.fbo);
        glViewport(0, 0, dst.w, dst.h);
        glBindTexture(GL_TEXTURE_2D, src->tex);
        glUniform2f(G.downTexel, 1.0f / (float)src->w, 1.0f / (float)src->h);
        glUniform1f(G.downOffset, 1.5f);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        src = &dst;
    }
    // Up passes back to level 0 (half resolution)
    glUseProgram(G.progUp);
    glUniform1i(G.upTex, 0);
    for (int i = G.levelCount - 2; i >= 0; i--)
    {
        Fbo& dst = G.levels[i];
        glBindFramebuffer(GL_FRAMEBUFFER, dst.fbo);
        glViewport(0, 0, dst.w, dst.h);
        glBindTexture(GL_TEXTURE_2D, src->tex);
        glUniform2f(G.upTexel, 1.0f / (float)src->w, 1.0f / (float)src->h);
        glUniform1f(G.upOffset, 1.5f);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        src = &dst;
    }
}

unsigned HashBackdrop(const Backdrop& bd)
{
    unsigned h = 2166136261u;
    const unsigned char* p = (const unsigned char*)&bd;
    for (size_t i = 0; i < sizeof(Backdrop); i++)
        h = (h ^ p[i]) * 16777619u;
    return h;
}

// Converts a UI-space rectangle to framebuffer pixels (GL orientation).
void ToFramebuffer(float x0, float y0, float x1, float y1, float out[4])
{
    float fx0 = (x0 - G.displayPos.x) * G.fbScale.x;
    float fx1 = (x1 - G.displayPos.x) * G.fbScale.x;
    float fy0 = (y0 - G.displayPos.y) * G.fbScale.y;
    float fy1 = (y1 - G.displayPos.y) * G.fbScale.y;
    out[0] = fx0;
    out[1] = (float)G.fbH - fy1;
    out[2] = fx1;
    out[3] = (float)G.fbH - fy0;
}

void PanelCallback(const ImDrawList*, const ImDrawCmd* cmd)
{
    if (!G.ok || !cmd->UserCallbackData)
        return;
    PanelCmd pc;
    std::memcpy(&pc, cmd->UserCallbackData, sizeof(PanelCmd));
    const Material& m = pc.m;

    const float s = G.fbScale.x; // UI units -> framebuffer pixels
    float rect[4];
    ToFramebuffer(pc.x0, pc.y0, pc.x1, pc.y1, rect);
    if (rect[2] - rect[0] < 1.0f || rect[3] - rect[1] < 1.0f)
        return;

    const float shadowPx = m.shadowSize * s;
    const float pad = (m.shadow > 0.0f ? shadowPx * 1.6f : 0.0f) + 2.0f;
    float qx0 = rect[0] - pad, qy0 = rect[1] - pad - shadowPx * 0.35f, qx1 = rect[2] + pad, qy1 = rect[3] + pad;

    // Clip rectangle
    float clip[4];
    ToFramebuffer(cmd->ClipRect.x, cmd->ClipRect.y, cmd->ClipRect.z, cmd->ClipRect.w, clip);
    int cx0 = (int)std::floor(clip[0]), cy0 = (int)std::floor(clip[1]);
    int cx1 = (int)std::ceil(clip[2]), cy1 = (int)std::ceil(clip[3]);
    if (cx1 <= cx0 || cy1 <= cy0)
        return;

    glEnable(GL_SCISSOR_TEST);
    glScissor(cx0, cy0, cx1 - cx0, cy1 - cy0);
    glEnable(GL_BLEND);
    glBlendEquation(GL_FUNC_ADD);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glViewport(0, 0, G.fbW, G.fbH);

    glUseProgram(G.progPanel);
    glBindVertexArray(G.vao);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, G.levels[0].tex);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, G.scene.tex);

    const PanelUniforms& u = G.pu;
    const float fw = (float)G.fbW, fh = (float)G.fbH;
    glUniform4f(u.quad, qx0 / fw * 2.0f - 1.0f, qy0 / fh * 2.0f - 1.0f, qx1 / fw * 2.0f - 1.0f, qy1 / fh * 2.0f - 1.0f);
    glUniform1i(u.scene, 0);
    glUniform1i(u.blur, 1);
    glUniform2f(u.fb, fw, fh);
    glUniform4f(u.rect, rect[0], rect[1], rect[2], rect[3]);
    glUniform1f(u.radius, pc.rounding * s);
    glUniform1f(u.rim, m.rim * s);
    glUniform1f(u.refract, m.refraction * 24.0f * s);
    glUniform1f(u.frost, m.frost);
    glUniform4f(u.tint, m.tint.x, m.tint.y, m.tint.z, m.tint.w);
    glUniform1f(u.highlight, m.highlight);
    glUniform1f(u.shadow, m.shadow);
    glUniform1f(u.shadowSize, shadowPx);
    glUniform1f(u.alpha, m.alpha);
    glUniform1f(u.chroma, m.chroma * 1.6f * s);
    glUniform4f(u.glow, m.glow.x, m.glow.y, m.glow.z, m.glow.w);
    glUniform1f(u.px, s);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

    glBindVertexArray(0);
}

void CaptureCallback(const ImDrawList*, const ImDrawCmd*)
{
    if (!G.ok)
        return;
    GLint drawFbo = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFbo);
    glDisable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)drawFbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, G.scene.fbo);
    glBlitFramebuffer(0, 0, G.fbW, G.fbH, 0, 0, G.scene.w, G.scene.h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    SetupFullscreenState();
    RunBlur();
    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)drawFbo);
    glViewport(0, 0, G.fbW, G.fbH);
    glActiveTexture(GL_TEXTURE0);
    glBindVertexArray(0);
    G.dirty = true; // next frame must re-render the wallpaper into 'scene'
}

void AddResetCallback(ImDrawList* dl)
{
    ImDrawCallback reset = ImGui::GetPlatformIO().DrawCallback_ResetRenderState;
    if (reset)
        dl->AddCallback(reset, nullptr);
}

} // namespace

// ---------------------------------------------------------------------------

bool Init()
{
    glGenVertexArrays(1, &G.vao);
    G.progBg    = Link(kFullscreenVS, kBackgroundFS, "background");
    G.progDown  = Link(kFullscreenVS, kDownFS, "blur-down");
    G.progUp    = Link(kFullscreenVS, kUpFS, "blur-up");
    G.progPanel = Link(kPanelVS, kPanelFS, "glass-panel");
    G.ok = G.progBg && G.progDown && G.progUp && G.progPanel;
    if (!G.ok)
    {
        std::fprintf(stderr, "[BluePug] liquid glass disabled (shader problems), using flat fallback\n");
        return false;
    }
    G.bgRes     = glGetUniformLocation(G.progBg, "u_res");
    G.bgTime    = glGetUniformLocation(G.progBg, "u_time");
    G.bgPx      = glGetUniformLocation(G.progBg, "u_px");
    G.bgTop     = glGetUniformLocation(G.progBg, "u_top");
    G.bgBottom  = glGetUniformLocation(G.progBg, "u_bottom");
    G.bgBlob    = glGetUniformLocation(G.progBg, "u_blob");
    G.bgPattern = glGetUniformLocation(G.progBg, "u_pattern");
    G.bgDark    = glGetUniformLocation(G.progBg, "u_dark");
    G.downTex    = glGetUniformLocation(G.progDown, "u_tex");
    G.downTexel  = glGetUniformLocation(G.progDown, "u_texel");
    G.downOffset = glGetUniformLocation(G.progDown, "u_offset");
    G.upTex      = glGetUniformLocation(G.progUp, "u_tex");
    G.upTexel    = glGetUniformLocation(G.progUp, "u_texel");
    G.upOffset   = glGetUniformLocation(G.progUp, "u_offset");
    PanelUniforms& u = G.pu;
    GLuint p = G.progPanel;
    u.quad       = glGetUniformLocation(p, "u_quad");
    u.scene      = glGetUniformLocation(p, "u_scene");
    u.blur       = glGetUniformLocation(p, "u_blur");
    u.fb         = glGetUniformLocation(p, "u_fb");
    u.rect       = glGetUniformLocation(p, "u_rect");
    u.radius     = glGetUniformLocation(p, "u_radius");
    u.rim        = glGetUniformLocation(p, "u_rim");
    u.refract    = glGetUniformLocation(p, "u_refract");
    u.frost      = glGetUniformLocation(p, "u_frost");
    u.tint       = glGetUniformLocation(p, "u_tint");
    u.highlight  = glGetUniformLocation(p, "u_highlight");
    u.shadow     = glGetUniformLocation(p, "u_shadow");
    u.shadowSize = glGetUniformLocation(p, "u_shadowSize");
    u.alpha      = glGetUniformLocation(p, "u_alpha");
    u.chroma     = glGetUniformLocation(p, "u_chroma");
    u.glow       = glGetUniformLocation(p, "u_glow");
    u.px         = glGetUniformLocation(p, "u_px");
    return true;
}

void Shutdown()
{
    DestroyFbo(G.scene);
    for (Fbo& f : G.levels)
        DestroyFbo(f);
    if (G.progBg) glDeleteProgram(G.progBg);
    if (G.progDown) glDeleteProgram(G.progDown);
    if (G.progUp) glDeleteProgram(G.progUp);
    if (G.progPanel) glDeleteProgram(G.progPanel);
    if (G.vao) glDeleteVertexArrays(1, &G.vao);
    G = State{};
}

bool IsAvailable() { return G.ok; }

void RenderBackdrop(int fbWidth, int fbHeight, float time, float uiScale, const Backdrop& bd)
{
    G.fbW = fbWidth;
    G.fbH = fbHeight;
    G.uiScale = uiScale;
    if (!G.ok)
    {
        glViewport(0, 0, fbWidth, fbHeight);
        glDisable(GL_SCISSOR_TEST);
        glClearColor(bd.bottom.x, bd.bottom.y, bd.bottom.z, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        return;
    }

    bool resized = !EnsureFbo(G.scene, fbWidth, fbHeight) || G.scene.w != fbWidth || G.scene.h != fbHeight;
    int levels = (fbWidth > 2200 || fbHeight > 1400) ? 5 : 4;
    if (levels != G.levelCount)
    {
        G.levelCount = levels;
        G.dirty = true;
    }
    int w = fbWidth, h = fbHeight;
    for (int i = 0; i < G.levelCount; i++)
    {
        w = (w + 1) / 2;
        h = (h + 1) / 2;
        int ow = G.levels[i].w, oh = G.levels[i].h;
        EnsureFbo(G.levels[i], w, h);
        if (ow != w || oh != h)
            G.dirty = true;
    }

    unsigned hash = HashBackdrop(bd);
    if (resized || hash != G.lastBackdropHash || time != G.lastTime || uiScale != G.lastScale)
        G.dirty = true;

    SetupFullscreenState();
    if (G.dirty)
    {
        glBindFramebuffer(GL_FRAMEBUFFER, G.scene.fbo);
        glViewport(0, 0, G.scene.w, G.scene.h);
        glUseProgram(G.progBg);
        glUniform2f(G.bgRes, (float)G.scene.w, (float)G.scene.h);
        glUniform1f(G.bgTime, time);
        glUniform1f(G.bgPx, uiScale);
        glUniform3f(G.bgTop, bd.top.x, bd.top.y, bd.top.z);
        glUniform3f(G.bgBottom, bd.bottom.x, bd.bottom.y, bd.bottom.z);
        float blobs[12];
        for (int i = 0; i < 4; i++)
        {
            blobs[i * 3 + 0] = bd.blobs[i].x;
            blobs[i * 3 + 1] = bd.blobs[i].y;
            blobs[i * 3 + 2] = bd.blobs[i].z;
        }
        glUniform3fv(G.bgBlob, 4, blobs);
        glUniform4f(G.bgPattern, bd.pattern.x, bd.pattern.y, bd.pattern.z, bd.pattern.w);
        glUniform1f(G.bgDark, bd.dark);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        RunBlur();
        G.dirty = false;
        G.lastBackdropHash = hash;
        G.lastTime = time;
        G.lastScale = uiScale;
    }

    // Present the wallpaper.
    glBindFramebuffer(GL_READ_FRAMEBUFFER, G.scene.fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    glBlitFramebuffer(0, 0, G.scene.w, G.scene.h, 0, 0, fbWidth, fbHeight, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, fbWidth, fbHeight);
    glBindVertexArray(0);
    glUseProgram(0);
}

void BeginDraw(const ImDrawData* dd)
{
    G.displayPos = dd->DisplayPos;
    G.fbScale = dd->FramebufferScale;
}

void Panel(ImDrawList* dl, const ImVec2& min, const ImVec2& max, float rounding, const Material& m)
{
    if (m.alpha <= 0.001f || max.x - min.x < 1.0f || max.y - min.y < 1.0f)
        return;
    if (!G.ok)
    {
        // Flat fallback: translucent tinted rounded rect with a soft border.
        ImU32 fill = ImGui::GetColorU32(ImVec4(m.tint.x, m.tint.y, m.tint.z, (0.35f + m.tint.w) * m.alpha));
        ImU32 border = ImGui::GetColorU32(ImVec4(1, 1, 1, 0.25f * m.highlight * m.alpha));
        dl->AddRectFilled(min, max, fill, rounding);
        dl->AddRect(min, max, border, rounding, 1.0f);
        return;
    }
    PanelCmd pc;
    pc.x0 = min.x;
    pc.y0 = min.y;
    pc.x1 = max.x;
    pc.y1 = max.y;
    pc.rounding = rounding;
    pc.m = m;
    dl->AddCallback(PanelCallback, &pc, sizeof(pc));
    AddResetCallback(dl);
}

void CaptureBackdrop(ImDrawList* dl)
{
    if (!G.ok)
        return;
    dl->AddCallback(CaptureCallback, nullptr);
    AddResetCallback(dl);
}

bool ReadFramebuffer(int width, int height, unsigned char* out)
{
    if (width <= 0 || height <= 0)
        return false;
    std::vector<unsigned char> tmp((size_t)width * height * 4);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, tmp.data());
    const size_t row = (size_t)width * 4;
    for (int y = 0; y < height; y++)
        std::memcpy(out + (size_t)y * row, tmp.data() + (size_t)(height - 1 - y) * row, row);
    return true;
}

bool RenderDrawListToRGBA(ImDrawList* dl, int width, int height, unsigned char* out)
{
    Fbo f;
    if (!EnsureFbo(f, width, height))
    {
        DestroyFbo(f);
        return false;
    }
    GLint prevFbo = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, f.fbo);
    glViewport(0, 0, width, height);
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);

    ImDrawData dd;
    dd.Valid = true;
    dd.DisplayPos = ImVec2(0, 0);
    dd.DisplaySize = ImVec2((float)width, (float)height);
    dd.FramebufferScale = ImVec2(1, 1);
    dd.Textures = &ImGui::GetPlatformIO().Textures;
    dd.AddDrawList(dl);
    ImGui_ImplOpenGL3_RenderDrawData(&dd);

    bool ok = ReadFramebuffer(width, height, out);
    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
    DestroyFbo(f);
    return ok;
}

} // namespace glass
