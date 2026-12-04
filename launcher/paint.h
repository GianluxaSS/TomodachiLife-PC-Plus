// Vector primitives & UTF-8 Latin-1 font atlas for TomodachiLauncher.
#pragma once

#ifndef _USE_MATH_DEFINES
#define _USE_MATH_DEFINES
#endif
#include <SDL3/SDL.h>
#include "stb_truetype.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <string>
#include <vector>

struct Color {
    float r = 1, g = 1, b = 1, a = 1;
};

inline const Color kWhite{1, 1, 1, 1}, kGold{0.96f, 0.72f, 0.16f, 1}, kDim{1, 1, 1, 0.65f},
    kGood{0.25f, 0.78f, 0.45f, 1}, kBad{0.92f, 0.34f, 0.36f, 1};

struct Image {
    SDL_Texture* texture = nullptr;
    float width = 0, height = 0;
};

class Painter {
public:
    explicit Painter(SDL_Renderer* r) : r_(r) {}

    void quad(float x0, float y0, Color c0, float x1, float y1, Color c1,
              float x2, float y2, Color c2, float x3, float y3, Color c3) {
        SDL_Vertex v[4] = {
            {{x0, y0}, {c0.r, c0.g, c0.b, c0.a}, {0, 0}},
            {{x1, y1}, {c1.r, c1.g, c1.b, c1.a}, {0, 0}},
            {{x2, y2}, {c2.r, c2.g, c2.b, c2.a}, {0, 0}},
            {{x3, y3}, {c3.r, c3.g, c3.b, c3.a}, {0, 0}},
        };
        const int idx[6] = {0, 1, 2, 0, 2, 3};
        SDL_RenderGeometry(r_, nullptr, v, 4, idx, 6);
    }

    void rect(float x, float y, float w, float h, Color tl, Color tr, Color br, Color bl) {
        quad(x, y, tl, x + w, y, tr, x + w, y + h, br, x, y + h, bl);
    }

    void rect(float x, float y, float w, float h, Color c) {
        rect(x, y, w, h, c, c, c, c);
    }

    void circle(float cx, float cy, float radius, Color c, int segs = 28) {
        if (radius <= 0.1f || c.a <= 0.001f) return;
        std::vector<SDL_Vertex> v(size_t(segs + 1));
        std::vector<int> idx(size_t(segs * 3));
        const SDL_FColor fc{c.r, c.g, c.b, c.a};
        v[0] = {{cx, cy}, fc, {0, 0}};
        for (int i = 0; i < segs; i++) {
            const float a = float(2.0 * M_PI * i / segs);
            v[size_t(i + 1)] = {{cx + std::cos(a) * radius, cy + std::sin(a) * radius}, fc, {0, 0}};
            idx[size_t(i * 3)] = 0;
            idx[size_t(i * 3 + 1)] = i + 1;
            idx[size_t(i * 3 + 2)] = (i + 1) % segs + 1;
        }
        SDL_RenderGeometry(r_, nullptr, v.data(), int(v.size()), idx.data(), int(idx.size()));
    }

    void round_rect(float x, float y, float w, float h, float r, Color c) {
        if (w <= 0.1f || h <= 0.1f || c.a <= 0.001f) return;
        r = std::max(0.0f, std::min({r, w * 0.5f, h * 0.5f}));
        if (r < 0.5f) {
            rect(x, y, w, h, c);
            return;
        }
        const int arc = 6;
        const int pts = arc * 4;
        std::vector<SDL_Vertex> v(size_t(pts + 1));
        std::vector<int> idx(size_t(pts * 3));
        const SDL_FColor fc{c.r, c.g, c.b, c.a};
        v[0] = {{x + w * 0.5f, y + h * 0.5f}, fc, {0, 0}};
        const float cx[4] = {x + w - r, x + w - r, x + r, x + r};
        const float cy[4] = {y + h - r, y + r, y + r, y + h - r};
        const float a0[4] = {0.0f, float(1.5 * M_PI), float(M_PI), float(0.5 * M_PI)};
        // Clockwise order starting bottom-right: (br -> tr -> tl -> bl) wait: Y increases downward!
        // In screen coords (Y down): 0 rad = +X (right), pi/2 = +Y (down), pi = -X (left), 1.5*pi = -Y (up)
        const float sa[4] = {0.0f, float(0.5 * M_PI), float(M_PI), float(1.5 * M_PI)};
        const float scx[4] = {x + w - r, x + r, x + r, x + w - r};
        const float scy[4] = {y + h - r, y + h - r, y + r, y + r};
        int p = 1;
        for (int q = 0; q < 4; q++) {
            for (int k = 0; k < arc; k++) {
                const float a = sa[q] + (float(M_PI * 0.5) * k) / float(arc - 1);
                v[size_t(p++)] = {{scx[q] + std::cos(a) * r, scy[q] + std::sin(a) * r}, fc, {0, 0}};
            }
        }
        (void)cx;
        (void)cy;
        (void)a0;
        for (int i = 0; i < pts; i++) {
            idx[size_t(i * 3)] = 0;
            idx[size_t(i * 3 + 1)] = i + 1;
            idx[size_t(i * 3 + 2)] = (i + 1) % pts + 1;
        }
        SDL_RenderGeometry(r_, nullptr, v.data(), int(v.size()), idx.data(), int(idx.size()));
    }

    void round_rect_border(float x, float y, float w, float h, float r, float t, Color fill, Color stroke) {
        if (stroke.a > 0.001f && t > 0.0f) {
            round_rect(x, y, w, h, r, stroke);
            round_rect(x + t, y + t, std::max(0.0f, w - 2.0f * t), std::max(0.0f, h - 2.0f * t),
                       std::max(0.0f, r - t), fill);
        } else {
            round_rect(x, y, w, h, r, fill);
        }
    }

    void pill(float x, float y, float w, float h, Color c) {
        round_rect(x, y, w, h, h * 0.5f, c);
    }

    void image(const Image& img, SDL_FRect dst) {
        if (img.texture) SDL_RenderTexture(r_, img.texture, nullptr, &dst);
    }

    void line(float x1, float y1, float x2, float y2, float t, Color c) {
        const float dx = x2 - x1, dy = y2 - y1;
        const float len = std::sqrt(dx * dx + dy * dy);
        if (len < 0.1f) return;
        const float nx = (-dy / len) * (t * 0.5f), ny = (dx / len) * (t * 0.5f);
        quad(x1 + nx, y1 + ny, c, x2 + nx, y2 + ny, c, x2 - nx, y2 - ny, c, x1 - nx, y1 - ny, c);
    }

    void chevron(float cx, float cy, float s, int dir, float t, Color c) {
        const float hw = s * 0.35f * float(dir), hh = s * 0.45f;
        line(cx - hw, cy - hh, cx + hw, cy, t, c);
        line(cx + hw, cy, cx - hw, cy + hh, t, c);
    }

    void check(float x, float y, float s, float t, Color c) {
        line(x, y + s * 0.52f, x + s * 0.38f, y + s * 0.88f, t, c);
        line(x + s * 0.38f, y + s * 0.88f, x + s, y + s * 0.14f, t, c);
    }

    void cross(float x, float y, float s, float t, Color c) {
        line(x, y, x + s, y + s, t, c);
        line(x + s, y, x, y + s, t, c);
    }

    void spinner(float cx, float cy, float r, float t, float time, Color c) {
        const int steps = 16;
        const float spin = time * 4.5f;
        for (int i = 0; i < steps; i++) {
            const float a0 = spin + float(2.0 * M_PI * i / (steps + 4));
            const float a1 = spin + float(2.0 * M_PI * (i + 1) / (steps + 4));
            Color sc = c;
            sc.a *= float(i + 1) / float(steps);
            line(cx + std::cos(a0) * r, cy + std::sin(a0) * r, cx + std::cos(a1) * r, cy + std::sin(a1) * r, t, sc);
        }
    }

private:
    SDL_Renderer* r_;
};

class Font {
public:
    ~Font() {
        if (tex_) SDL_DestroyTexture(tex_);
    }

    bool open(std::initializer_list<std::filesystem::path> paths) {
        for (const auto& p : paths) {
            std::ifstream f(p, std::ios::binary);
            if (!f) continue;
            ttf_.assign(std::istreambuf_iterator<char>(f), {});
            if (!ttf_.empty()) return true;
        }
        return false;
    }

    float width(SDL_Renderer* r, const std::string& text, float px) {
        return draw_impl(r, 0, 0, text, px, {1, 1, 1, 1}, false, true);
    }

    float draw(SDL_Renderer* r, float x, float y, const std::string& text, float px, Color c, bool shadow = true) {
        if (shadow && c.a > 0.05f) {
            Color sh{0.02f, 0.03f, 0.06f, c.a * 0.35f};
            draw_impl(r, x + 1.0f, y + 1.2f, text, px, sh, true, false);
        }
        return draw_impl(r, x, y, text, px, c, true, false);
    }

private:
    static uint32_t next_cp(const char*& p, const char* end) {
        unsigned char c = (unsigned char)*p++;
        uint32_t cp = c;
        if (c < 0x80) {
        } else if ((c & 0xE0) == 0xC0 && p < end) {
            cp = ((c & 0x1F) << 6) | ((unsigned char)*p++ & 0x3F);
        } else if ((c & 0xF0) == 0xE0 && p + 1 < end) {
            cp = ((c & 0x0F) << 12) | (((unsigned char)p[0] & 0x3F) << 6) | ((unsigned char)p[1] & 0x3F);
            p += 2;
        } else if ((c & 0xF8) == 0xF0 && p + 2 < end) {
            cp = ((c & 0x07) << 18) | (((unsigned char)p[0] & 0x3F) << 12) | (((unsigned char)p[1] & 0x3F) << 6) | ((unsigned char)p[2] & 0x3F);
            p += 3;
        }
        switch (cp) {
        case 0x2013: case 0x2014: return '-';
        case 0x2018: case 0x2019: return '\'';
        case 0x201C: case 0x201D: return '"';
        case 0x2022: return 0xB7;
        case 0x2190: return '<';
        case 0x2192: return '>';
        case 0x00A0: return ' ';
        default: return cp;
        }
    }

    void ensure(SDL_Renderer* r) {
        if (tex_ || ttf_.empty()) return;
        const int W = 1024, H = 1024;
        std::vector<unsigned char> alpha(size_t(W * H), 0);
        stbtt_pack_context pc{};
        if (!stbtt_PackBegin(&pc, alpha.data(), W, H, 0, 2, nullptr)) return;
        stbtt_PackSetOversampling(&pc, 2, 2);
        chars_.resize(kGlyphCount);
        stbtt_PackFontRange(&pc, ttf_.data(), 0, kAtlasPx, kFirstGlyph, kGlyphCount, chars_.data());
        stbtt_PackEnd(&pc);

        std::vector<uint32_t> rgba(size_t(W * H));
        for (size_t i = 0; i < rgba.size(); i++) rgba[i] = 0x00FFFFFFu | (uint32_t(alpha[i]) << 24);
        tex_ = SDL_CreateTexture(r, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, W, H);
        if (tex_) {
            SDL_UpdateTexture(tex_, nullptr, rgba.data(), W * 4);
            SDL_SetTextureBlendMode(tex_, SDL_BLENDMODE_BLEND);
            SDL_SetTextureScaleMode(tex_, SDL_SCALEMODE_LINEAR);
        }
    }

    float draw_impl(SDL_Renderer* r, float x, float y, const std::string& text, float px, Color c, bool emit, bool measure_only) {
        ensure(r);
        if (!tex_) return 0.0f;
        const float scale = px / kAtlasPx;
        float cx = x, cy = y;
        const char* p = text.data();
        const char* end = p + text.size();
        const SDL_FColor fc{c.r, c.g, c.b, c.a};
        const float inv = 1.0f / 1024.0f;
        std::vector<SDL_Vertex> verts;
        std::vector<int> idx;
        if (emit && !measure_only) {
            verts.reserve(text.size() * 4);
            idx.reserve(text.size() * 6);
        }
        while (p < end) {
            uint32_t cp = next_cp(p, end);
            if (cp == 0x2026) {
                for (int k = 0; k < 3; k++) {
                    const stbtt_packedchar& g = chars_['.' - kFirstGlyph];
                    if (emit && !measure_only && g.x1 > g.x0) {
                        const int base = int(verts.size());
                        const float x0 = cx + g.xoff * scale, y0 = cy + g.yoff * scale;
                        const float x1 = cx + g.xoff2 * scale, y1 = cy + g.yoff2 * scale;
                        const float u0 = g.x0 * inv, v0 = g.y0 * inv, u1 = g.x1 * inv, v1 = g.y1 * inv;
                        verts.push_back({{x0, y0}, fc, {u0, v0}});
                        verts.push_back({{x1, y0}, fc, {u1, v0}});
                        verts.push_back({{x1, y1}, fc, {u1, v1}});
                        verts.push_back({{x0, y1}, fc, {u0, v1}});
                        idx.push_back(base); idx.push_back(base + 1); idx.push_back(base + 2);
                        idx.push_back(base); idx.push_back(base + 2); idx.push_back(base + 3);
                    }
                    cx += g.xadvance * scale;
                }
                continue;
            }
            if (cp < kFirstGlyph || cp >= kFirstGlyph + kGlyphCount) cp = '?';
            const stbtt_packedchar& g = chars_[size_t(cp - kFirstGlyph)];
            if (emit && !measure_only && g.x1 > g.x0) {
                const int base = int(verts.size());
                const float x0 = cx + g.xoff * scale, y0 = cy + g.yoff * scale;
                const float x1 = cx + g.xoff2 * scale, y1 = cy + g.yoff2 * scale;
                const float u0 = g.x0 * inv, v0 = g.y0 * inv, u1 = g.x1 * inv, v1 = g.y1 * inv;
                verts.push_back({{x0, y0}, fc, {u0, v0}});
                verts.push_back({{x1, y0}, fc, {u1, v0}});
                verts.push_back({{x1, y1}, fc, {u1, v1}});
                verts.push_back({{x0, y1}, fc, {u0, v1}});
                idx.push_back(base); idx.push_back(base + 1); idx.push_back(base + 2);
                idx.push_back(base); idx.push_back(base + 2); idx.push_back(base + 3);
            }
            cx += g.xadvance * scale;
        }
        if (emit && !measure_only && !idx.empty()) {
            SDL_RenderGeometry(r, tex_, verts.data(), int(verts.size()), idx.data(), int(idx.size()));
        }
        return cx - x;
    }

    static constexpr int kFirstGlyph = 32;
    static constexpr int kGlyphCount = 224;  // 32..255 (ASCII + Latin-1 accents)
    static constexpr float kAtlasPx = 48.0f;

    std::vector<unsigned char> ttf_;
    std::vector<stbtt_packedchar> chars_;
    SDL_Texture* tex_ = nullptr;
};
