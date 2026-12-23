#include "gfx/GLRenderer.h"

#include <cstddef>

namespace bitlody::gfx {

using namespace juce::gl;

namespace {

const char* const kVertex = R"(#version 150
in vec4 aRect;
in ivec4 aClip;
in uvec4 aUv;
in vec4 aC0;
in vec4 aC1;
in vec4 aC2;
in uvec4 aMode;
in vec4 aP;
in float aDissolve;
uniform vec2 uView;
out vec2 vPos;
flat out vec4 vRect;
flat out ivec4 vClip;
flat out ivec4 vUv;
flat out vec4 vC0;
flat out vec4 vC1;
flat out vec4 vC2;
flat out ivec4 vMode;
flat out vec4 vP;
flat out float vDissolve;
void main() {
    int mode = int(aMode.x);
    float pad = mode == 1 ? aP.y + 1.0 : mode == 4 ? aP.x * 0.5 + 1.0 : (mode == 2 || mode >= 7) ? 0.0 : 1.0;
    vec2 lo = floor(aRect.xy - pad), hi = ceil(aRect.xy + aRect.zw + pad);
    vec2 corner = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1));
    vPos = mix(lo, hi, corner);
    vRect = aRect;
    vClip = aClip;
    vUv = ivec4(aUv);
    vC0 = aC0;
    vC1 = aC1;
    vC2 = aC2;
    vMode = ivec4(aMode);
    vP = aP;
    vDissolve = aDissolve;
    gl_Position = vec4(vPos.x / uView.x * 2.0 - 1.0, 1.0 - vPos.y / uView.y * 2.0, 0.0, 1.0);
}
)";

// Mirrors Painter::at in SoftRenderer.cpp.
const char* const kFragment = R"(#version 150
uniform sampler2D uAtlas;
uniform float uCell;
in vec2 vPos;
flat in vec4 vRect;
flat in ivec4 vClip;
flat in ivec4 vUv;
flat in vec4 vC0;
flat in vec4 vC1;
flat in vec4 vC2;
flat in ivec4 vMode;
flat in vec4 vP;
flat in float vDissolve;
out vec4 frag;

float cellHash(ivec2 c) {
    uint h = uint(c.x) * 374761393u + uint(c.y) * 668265263u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    h ^= h >> 16u;
    return float(h & 0xFFFFu) / 65536.0;
}
float smooth01(float x) { x = clamp(x, 0.0, 1.0); return x * x * (3.0 - 2.0 * x); }
float roundBox(vec2 p, vec2 b, float radius, int corners) {
    int bit = p.x < 0.0 ? (p.y < 0.0 ? 1 : 8) : (p.y < 0.0 ? 2 : 4);
    float r = (corners & bit) != 0 ? min(radius, min(b.x, b.y)) : 0.0;
    vec2 q = abs(p) - b + r;
    return min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - r;
}
vec4 texel(ivec2 t) { return texelFetch(uAtlas, vUv.xy + clamp(t, ivec2(0), vUv.zw - 1), 0); }

void main() {
    vec2 pos = floor(vPos) + 0.5;
    ivec2 pixel = ivec2(floor(vPos));
    if (pixel.x < vClip.x || pixel.y < vClip.y || pixel.x >= vClip.z || pixel.y >= vClip.w) discard;
    if (vDissolve > 0.0 && cellHash(ivec2(vec2(pixel) / uCell)) < vDissolve) discard;
    vec2 size = vRect.zw, half_ = size * 0.5, l = pos - vRect.xy, p = l - half_;
    int mode = vMode.x, a = vMode.y, b = vMode.z, flags = vMode.w;
    vec4 c = vC0;
    if (mode == 0) {
        float d = roundBox(p, half_, vP.x, a), outer = clamp(0.5 - d, 0.0, 1.0);
        if (b == 1) c = mix(vC0, vC1, clamp(l.y / size.y, 0.0, 1.0));
        else if (b == 2) c = mix(vC0, vC1, clamp(l.x / size.x, 0.0, 1.0));
        if (vP.y <= 0.0) c.a *= outer;
        else {
            float inner = clamp(0.5 - (d + vP.y), 0.0, 1.0), wf = inner * c.a, wb = (outer - inner) * vC2.a, sum = wf + wb;
            if (sum <= 0.0) discard;
            c = vec4((c.rgb * wf + vC2.rgb * wb) / sum, sum);
        }
    } else if (mode == 1) {
        c.a *= smooth01(0.5 - roundBox(p, half_, vP.x, 15) / (2.0 * vP.y));
    } else if (mode == 2) {
        if (any(lessThan(l, vec2(0.0))) || any(greaterThanEqual(l, size))) discard;
        vec2 t = l / size * vec2(vUv.zw);
        if ((flags & 2) != 0) t.x = float(vUv.z) - t.x;
        if ((flags & 4) != 0) t.y = float(vUv.w) - t.y;
        vec4 s;
        if (b == 1) {
            t -= 0.5;
            ivec2 i = ivec2(floor(t));
            vec2 f = t - floor(t);
            s = mix(mix(texel(i), texel(i + ivec2(1, 0)), f.x), mix(texel(i + ivec2(0, 1)), texel(i + ivec2(1, 1)), f.x), f.y);
        } else s = texel(ivec2(floor(t)));
        c = a == 1 ? vec4(c.rgb, c.a * s.a) : c * s;
    } else if (mode == 3) {
        float ra = half_.x - vP.x * 0.5, mid = (vP.y + vP.z) * 0.5, ap = (vP.z - vP.y) * 0.5, cs = cos(mid), sn = sin(mid);
        vec2 u = vec2(abs(p.x * cs + p.y * sn), p.x * sn - p.y * cs), sc = vec2(sin(ap), cos(ap));
        float d = (sc.y * u.x > sc.x * u.y ? length(u - sc * ra) : abs(length(u) - ra)) - vP.x * 0.5;
        c.a *= clamp(0.5 - d, 0.0, 1.0);
    } else if (mode == 4) {
        bool up = (flags & 4) != 0;
        vec2 s = vec2(0.0, up ? size.y : 0.0), e = vec2(size.x, up ? -size.y : size.y), w = l - s;
        float len2 = dot(e, e), t = len2 > 0.0 ? clamp(dot(w, e) / len2, 0.0, 1.0) : 0.0;
        c.a *= clamp(0.5 - (length(w - e * t) - vP.x * 0.5), 0.0, 1.0);
    } else if (mode == 5) {
        if (pos.x < vRect.x || pos.x >= vRect.x + size.x) discard;
        float t = l.x / size.x, m0 = (vP.y - vP.x) / size.x, m1 = (vP.w - vP.z) / size.x;
        float dTop = (l.y - mix(vP.x, vP.y, t)) / sqrt(1.0 + m0 * m0), dBottom = (mix(vP.z, vP.w, t) - l.y) / sqrt(1.0 + m1 * m1);
        c = mix(vC0, vC1, size.y > 0.0 ? clamp(l.y / size.y, 0.0, 1.0) : 0.0);
        c.a *= clamp(clamp(dTop + 0.5, 0.0, 1.0) + clamp(dBottom + 0.5, 0.0, 1.0) - 1.0, 0.0, 1.0);
    } else if (mode == 6) {
        float cover = clamp(0.5 - roundBox(p, half_, vP.z, 15), 0.0, 1.0), s = (l.x + l.y + vP.y) / vP.x;
        float f = abs(s - floor(s) - 0.5) * vP.x * 0.70710678;
        c = mix(vC0, vC1, clamp(f - vP.x * 0.17677670 + 0.5, 0.0, 1.0));
        c.a *= cover;
    } else if (mode == 7) {
        float cover = clamp(0.5 - roundBox(p, half_, float(a), 15), 0.0, 1.0);
        ivec2 cell = ivec2(floor(l / uCell));
        float d = length((vec2(cell) + 0.5) * uCell - vP.xy), v = d > vP.z ? 0.0 : clamp(1.0 - (vP.z - d) / vP.w, 0.0, 1.0);
        c.a = cellHash(cell) < v ? c.a * cover * (0.35 + 0.65 * v) : 0.0;
    } else {
        ivec2 cell = ivec2(floor(l / uCell));
        vec2 n = max(vec2(1.0), size / uCell), at = (vec2(cell) + 0.5) / n;
        float h = cellHash(cell), t = a == 0 ? at.x : a == 1 ? at.y : a == 3 ? length(at - 0.5) * 1.41421356 : 0.0;
        if (vP.x > (a == 2 ? h : t * 0.7 + h * 0.3)) discard;
    }
    if (c.a <= 0.0) discard;
    frag = vec4(c.rgb * c.a, (flags & 1) != 0 ? 0.0 : c.a);
}
)";

const char* const kAttributes[] = {"aRect", "aClip", "aUv", "aC0", "aC1", "aC2", "aMode", "aP", "aDissolve"};
constexpr GLuint kAttributeCount = 9;

}  // namespace

void GLRenderer::submit(DrawList& list) {
    const std::lock_guard<std::mutex> lock(mutex_);
    std::swap(pending_, list);
    hasPending_ = true;
}

void GLRenderer::capture(std::function<void(Image)> done) {
    const std::lock_guard<std::mutex> lock(mutex_);
    capture_ = std::move(done);
}

std::string GLRenderer::error() const { return state_.load() == State::failed ? error_ : std::string(); }

void GLRenderer::fail(const std::string& why) {
    error_ = why;
    state_.store(State::failed);
    juce::Logger::writeToLog("Bitlody: OpenGL renderer unavailable: " + juce::String(why));
}

unsigned int GLRenderer::buildProgram(const char* vertex, const char* fragment) {
    const auto compile = [&](GLenum type, const char* source) -> GLuint {
        const GLuint s = glCreateShader(type);
        glShaderSource(s, 1, &source, nullptr);
        glCompileShader(s);
        GLint ok = 0;
        glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (ok) return s;
        char log[2048] = {};
        glGetShaderInfoLog(s, sizeof(log) - 1, nullptr, log);
        fail(std::string("shader does not compile: ") + log);
        glDeleteShader(s);
        return 0;
    };
    const GLuint v = compile(GL_VERTEX_SHADER, vertex), f = v ? compile(GL_FRAGMENT_SHADER, fragment) : 0;
    if (!f) {
        if (v) glDeleteShader(v);
        return 0;
    }
    const GLuint p = glCreateProgram();
    glAttachShader(p, v);
    glAttachShader(p, f);
    for (GLuint i = 0; i < kAttributeCount; ++i) glBindAttribLocation(p, i, kAttributes[i]);
    glBindFragDataLocation(p, 0, "frag");
    glLinkProgram(p);
    glDeleteShader(v);
    glDeleteShader(f);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (ok) return p;
    char log[2048] = {};
    glGetProgramInfoLog(p, sizeof(log) - 1, nullptr, log);
    fail(std::string("shader does not link: ") + log);
    glDeleteProgram(p);
    return 0;
}

void GLRenderer::newOpenGLContextCreated() {
    state_.store(State::waiting);
    GLint major = 0, minor = 0;
    glGetIntegerv(GL_MAJOR_VERSION, &major);
    glGetIntegerv(GL_MINOR_VERSION, &minor);
    if (major * 10 + minor < 32 || glVertexAttribDivisor == nullptr) {
        fail("OpenGL 3.2 with instancing is required, the driver offers " + std::to_string(major) + "." + std::to_string(minor));
        return;
    }
    program_ = buildProgram(kVertex, kFragment);
    if (!program_) return;
    uView_ = glGetUniformLocation(program_, "uView");
    uCell_ = glGetUniformLocation(program_, "uCell");
    uAtlas_ = glGetUniformLocation(program_, "uAtlas");

    glGenVertexArrays(1, &vao_);
    glBindVertexArray(vao_);
    glGenBuffers(1, &vbo_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    const auto stride = static_cast<GLsizei>(sizeof(Quad));
    const auto at = [](std::size_t offset) { return reinterpret_cast<const void*>(offset); };
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, stride, at(offsetof(Quad, x)));
    glVertexAttribIPointer(1, 4, GL_SHORT, stride, at(offsetof(Quad, clip)));
    glVertexAttribIPointer(2, 4, GL_UNSIGNED_SHORT, stride, at(offsetof(Quad, uv)));
    glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_TRUE, stride, at(offsetof(Quad, c0)));
    glVertexAttribPointer(4, 4, GL_UNSIGNED_BYTE, GL_TRUE, stride, at(offsetof(Quad, c1)));
    glVertexAttribPointer(5, 4, GL_UNSIGNED_BYTE, GL_TRUE, stride, at(offsetof(Quad, c2)));
    glVertexAttribIPointer(6, 4, GL_UNSIGNED_BYTE, stride, at(offsetof(Quad, mode)));
    glVertexAttribPointer(7, 4, GL_FLOAT, GL_FALSE, stride, at(offsetof(Quad, p0)));
    glVertexAttribPointer(8, 1, GL_FLOAT, GL_FALSE, stride, at(offsetof(Quad, dissolve)));
    for (GLuint i = 0; i < kAttributeCount; ++i) {
        glEnableVertexAttribArray(i);
        glVertexAttribDivisor(i, 1);
    }
    glBindVertexArray(0);

    glGenTextures(1, &texture_);
    glBindTexture(GL_TEXTURE_2D, texture_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, Atlas::kSize, Atlas::kSize, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    uploadAll_ = true;
    capacity_ = 0;
    state_.store(State::running);
}

void GLRenderer::openGLContextClosing() {
    if (program_) glDeleteProgram(program_);
    if (vbo_) glDeleteBuffers(1, &vbo_);
    if (vao_) glDeleteVertexArrays(1, &vao_);
    if (texture_) glDeleteTextures(1, &texture_);
    program_ = vbo_ = vao_ = texture_ = 0;
    if (state_.load() == State::running) state_.store(State::waiting);
}

void GLRenderer::drawTo(unsigned int framebuffer, int width, int height, const DrawList& list) {
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture_);
    atlas_.flush(uploadAll_, [](int x, int y, int w, int h, const std::uint32_t* px, int stride) {
        glPixelStorei(GL_UNPACK_ROW_LENGTH, stride);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glTexSubImage2D(GL_TEXTURE_2D, 0, x, y, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    });
    uploadAll_ = false;

    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    glViewport(0, 0, width, height);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    const auto bg = list.background;
    glClearColor(static_cast<float>(bg.r) / 255.0f, static_cast<float>(bg.g) / 255.0f, static_cast<float>(bg.b) / 255.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    if (!list.quads.empty()) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        glUseProgram(program_);
        glUniform2f(uView_, static_cast<float>(width), static_cast<float>(height));
        glUniform1f(uCell_, list.cell);
        glUniform1i(uAtlas_, 0);
        glBindVertexArray(vao_);
        glBindBuffer(GL_ARRAY_BUFFER, vbo_);
        const std::size_t bytes = list.quads.size() * sizeof(Quad);
        if (bytes > capacity_) capacity_ = bytes + bytes / 2;
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(capacity_), nullptr, GL_STREAM_DRAW);   // orphan: never wait for the GPU
        glBufferSubData(GL_ARRAY_BUFFER, 0, static_cast<GLsizeiptr>(bytes), list.quads.data());
        glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, static_cast<GLsizei>(list.quads.size()));
    }

    glBindVertexArray(0);
    glUseProgram(0);
}

void GLRenderer::renderOpenGL() {
    if (state_.load() != State::running) return;
    const auto t0 = juce::Time::getMillisecondCounterHiRes();
    std::function<void(Image)> capture;
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        if (hasPending_) {
            std::swap(current_, pending_);
            hasPending_ = false;
        }
        capture = std::exchange(capture_, nullptr);
    }
    if (current_.width <= 0 || current_.height <= 0) return;

    GLint target = 0, viewport[4] = {};
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &target);
    glGetIntegerv(GL_VIEWPORT, viewport);   // JUCE sets it to the physical size of the component
    drawTo(static_cast<unsigned int>(target), viewport[2], viewport[3], current_);

    if (capture) {
        GLuint fbo = 0, tex = 0;
        const int w = current_.width, h = current_.height;
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glGenFramebuffers(1, &fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
        drawTo(fbo, w, h, current_);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        Image flipped(w, h), out(w, h);
        glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, flipped.pixels.data());
        for (int y = 0; y < h; ++y) std::copy_n(&flipped.at(0, h - 1 - y), w, &out.at(0, y));
        glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(target));
        glDeleteFramebuffers(1, &fbo);
        glDeleteTextures(1, &tex);
        capture(std::move(out));
    }
    frameMs_.store(juce::Time::getMillisecondCounterHiRes() - t0);
}

}  // namespace bitlody::gfx
