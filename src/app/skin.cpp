#include "skin.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

#include "imgui_internal.h"
#include "platform/mac.h"

namespace skin {

Fonts fonts;

namespace {

TextureInfo g_textures[static_cast<int>(Tex::Count)];

// ---- small deterministic RNG so textures look the same on every launch ---------------------
struct Rng {
    uint32_t s;
    explicit Rng(uint32_t seed) : s(seed) {}
    uint32_t next() {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return s;
    }
    float f() { return (next() & 0xFFFFFF) / float(0xFFFFFF); }  // 0..1
    float sym() { return f() * 2.0f - 1.0f; }                    // -1..1
};

uint8_t clamp8(float v) { return static_cast<uint8_t>(std::clamp(v, 0.0f, 255.0f)); }

void put(std::vector<uint8_t>& px, int w, int x, int y, float r, float g, float b, float a = 255) {
    size_t i = (static_cast<size_t>(y) * w + x) * 4;
    px[i] = clamp8(r);
    px[i + 1] = clamp8(g);
    px[i + 2] = clamp8(b);
    px[i + 3] = clamp8(a);
}

// Periodic box blur, so the texture still tiles.
void blurPeriodic(std::vector<float>& v, int radius) {
    int n = static_cast<int>(v.size());
    std::vector<float> out(v.size());
    float acc = 0;
    for (int i = -radius; i <= radius; ++i) acc += v[(i + n) % n];
    for (int i = 0; i < n; ++i) {
        out[i] = acc / (2 * radius + 1);
        acc += v[(i + radius + 1) % n] - v[(i - radius + n) % n];
    }
    v.swap(out);
}

std::vector<uint8_t> makeLinen(int w, int h) {
    Rng r(0x1F2E3D4C);
    std::vector<float> row(h), col(w);
    for (auto& v : row) v = r.sym();
    for (auto& v : col) v = r.sym();
    std::vector<uint8_t> px(static_cast<size_t>(w) * h * 4);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float weave = ((x + y) & 1) ? 2.5f : -2.5f;
            float v = 50 + row[y] * 7 + col[x] * 6 + weave + r.sym() * 5;
            put(px, w, x, y, v, v + 2, v + 6);
        }
    return px;
}

std::vector<uint8_t> makeMetal(int w, int h) {
    Rng r(0xA5A5F00D);
    std::vector<uint8_t> px(static_cast<size_t>(w) * h * 4);
    std::vector<float> line(w);
    for (int y = 0; y < h; ++y) {
        for (auto& v : line) v = r.sym();
        blurPeriodic(line, 18);
        blurPeriodic(line, 9);
        float rowTone = r.sym() * 4;
        for (int x = 0; x < w; ++x) {
            float v = 206 + rowTone + line[x] * 55 + r.sym() * 2.5f;
            put(px, w, x, y, v, v, v + 2);
        }
    }
    return px;
}

std::vector<uint8_t> makeLeather(int w, int h) {
    Rng r(0xBEEFCAFE);
    const int n = 520;
    std::vector<ImVec2> pts(n);
    for (auto& p : pts) p = ImVec2(r.f() * w, r.f() * h);
    std::vector<uint8_t> px(static_cast<size_t>(w) * h * 4);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float d1 = 1e9f, d2 = 1e9f;
            for (const auto& p : pts) {
                float dx = std::fabs(x - p.x), dy = std::fabs(y - p.y);
                dx = std::min(dx, w - dx);
                dy = std::min(dy, h - dy);
                float d = std::sqrt(dx * dx + dy * dy);
                if (d < d1) { d2 = d1; d1 = d; }
                else if (d < d2) d2 = d;
            }
            float crease = std::clamp(1.0f - (d2 - d1) / 1.6f, 0.0f, 1.0f);
            float bump = std::clamp(1.0f - d1 / 7.0f, 0.0f, 1.0f);
            float k = 0.90f + 0.14f * bump - 0.16f * crease + r.sym() * 0.05f;
            put(px, w, x, y, 118 * k, 76 * k, 46 * k);
        }
    return px;
}

std::vector<uint8_t> makePaper(int w, int h) {
    Rng r(0x5EED1234);
    std::vector<uint8_t> px(static_cast<size_t>(w) * h * 4);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float n = r.sym() * 3.5f;
            put(px, w, x, y, 251 + n, 249 + n, 243 + n);
        }
    // a few faint fibres
    for (int i = 0; i < 120; ++i) {
        float x = r.f() * w, y = r.f() * h, a = r.f() * 6.28f, len = 4 + r.f() * 10;
        for (float t = 0; t < len; t += 0.5f) {
            int xi = (static_cast<int>(x + std::cos(a) * t) % w + w) % w;
            int yi = (static_cast<int>(y + std::sin(a) * t) % h + h) % h;
            size_t idx = (static_cast<size_t>(yi) * w + xi) * 4;
            for (int c = 0; c < 3; ++c) px[idx + c] = static_cast<uint8_t>(px[idx + c] - 6);
        }
    }
    return px;
}

// Cushion shading (van Wijk & van de Wetering): a parabolic bump lit from the top left. White where it
// faces the light, black where it faces away; alpha carries the strength so any base colour works.
std::vector<uint8_t> makePillow(int w, int h) {
    std::vector<uint8_t> px(static_cast<size_t>(w) * h * 4);
    const float lx = -0.45f, ly = -0.6f, lz = 0.66f;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float u = (x + 0.5f) / w, v = (y + 0.5f) / h;
            float nx = -(1.0f - 2.0f * u) * 1.6f, ny = -(1.0f - 2.0f * v) * 1.6f, nz = 1.0f;
            float len = std::sqrt(nx * nx + ny * ny + nz * nz);
            float diffuse = std::max(0.0f, (-nx * lx - ny * ly + nz * lz) / len);
            float d = diffuse - 0.62f;
            if (d >= 0) put(px, w, x, y, 255, 255, 255, std::min(255.0f, d * 420));
            else put(px, w, x, y, 0, 0, 0, std::min(255.0f, -d * 330));
        }
    return px;
}

void upload(Tex t, const std::vector<uint8_t>& px, int w, int h) {
    auto& info = g_textures[static_cast<int>(t)];
    info.id = static_cast<ImTextureID>(plat::createTexture(px.data(), w, h));
    info.size = ImVec2(static_cast<float>(w), static_cast<float>(h));
}

// Recolour vertices [v0, v1) with a vertical gradient, multiplying the existing alpha (keeps AA fringes).
void shadeVertical(ImDrawList* dl, int v0, int v1, float y0, float y1, ImU32 top, ImU32 bottom) {
    ImVec4 a = ImGui::ColorConvertU32ToFloat4(top), b = ImGui::ColorConvertU32ToFloat4(bottom);
    float span = std::max(1e-3f, y1 - y0);
    for (int i = v0; i < v1; ++i) {
        ImDrawVert& v = dl->VtxBuffer[i];
        float t = std::clamp((v.pos.y - y0) / span, 0.0f, 1.0f);
        float vertA = ((v.col >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f;
        ImVec4 c(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, (a.w + (b.w - a.w) * t) * vertA);
        v.col = ImGui::ColorConvertFloat4ToU32(c);
    }
}

}  // namespace

const TextureInfo& texture(Tex t) { return g_textures[static_cast<int>(t)]; }

// ---- colours -------------------------------------------------------------------------------

ImU32 rgba(int r, int g, int b, int a) { return IM_COL32(r, g, b, a); }

ImU32 mix(ImU32 a, ImU32 b, float t) {
    ImVec4 x = ImGui::ColorConvertU32ToFloat4(a), y = ImGui::ColorConvertU32ToFloat4(b);
    return ImGui::ColorConvertFloat4ToU32(
        ImVec4(x.x + (y.x - x.x) * t, x.y + (y.y - x.y) * t, x.z + (y.z - x.z) * t, x.w + (y.w - x.w) * t));
}
ImU32 lighten(ImU32 c, float t) { return mix(c, withAlpha(IM_COL32_WHITE, (c >> IM_COL32_A_SHIFT) & 0xFF), t); }
ImU32 darken(ImU32 c, float t) { return mix(c, withAlpha(IM_COL32_BLACK, (c >> IM_COL32_A_SHIFT) & 0xFF), t); }
ImU32 withAlpha(ImU32 c, int a) { return (c & ~IM_COL32_A_MASK) | (static_cast<ImU32>(std::clamp(a, 0, 255)) << IM_COL32_A_SHIFT); }

ImU32 categoryColor(int c) {
    static const ImU32 colors[] = {
        IM_COL32(146, 152, 160, 255),  // Other
        IM_COL32(163, 95, 216, 255),   // Video
        IM_COL32(63, 141, 230, 255),   // Audio
        IM_COL32(241, 154, 54, 255),   // Image
        IM_COL32(236, 200, 52, 255),   // Document
        IM_COL32(226, 87, 76, 255),    // Archive
        IM_COL32(64, 178, 160, 255),   // Code
        IM_COL32(111, 191, 63, 255),   // App
        IM_COL32(150, 128, 106, 255),  // System
        IM_COL32(224, 122, 168, 255),  // Cache
    };
    if (c < 0 || c >= static_cast<int>(IM_ARRAYSIZE(colors))) return colors[0];
    return colors[c];
}

// ---- init ----------------------------------------------------------------------------------

void init() {
    ImGuiIO& io = ImGui::GetIO();
    ImFontConfig cfg;
    cfg.FontNo = 0;
    cfg.OversampleH = 2;
    const char* lucida = "/System/Library/Fonts/LucidaGrande.ttc";
    fonts.regular = io.Fonts->AddFontFromFileTTF(lucida, 13.0f, &cfg);
    if (!fonts.regular) fonts.regular = io.Fonts->AddFontDefaultVector();
    ImFontConfig bcfg = cfg;
    bcfg.FontNo = 1;
    fonts.bold = io.Fonts->AddFontFromFileTTF(lucida, 13.0f, &bcfg);
    if (!fonts.bold) fonts.bold = fonts.regular;

    ImGuiStyle& s = ImGui::GetStyle();
    s.FontSizeBase = 13.0f;
    s.WindowPadding = ImVec2(0, 0);
    s.WindowBorderSize = 0;
    s.WindowRounding = 0;
    s.FramePadding = ImVec2(6, 4);
    s.FrameRounding = 4;
    s.PopupRounding = 6;
    s.PopupBorderSize = 1;
    s.ItemSpacing = ImVec2(8, 6);
    s.ScrollbarSize = 11;
    s.ScrollbarRounding = 6;
    s.GrabRounding = 4;
    s.ChildRounding = 0;
    s.ChildBorderSize = 0;
    s.SelectableTextAlign = ImVec2(0, 0.5f);

    ImVec4* c = s.Colors;
    c[ImGuiCol_Text] = ImVec4(0.12f, 0.12f, 0.13f, 1);
    c[ImGuiCol_TextDisabled] = ImVec4(0.45f, 0.47f, 0.50f, 1);
    c[ImGuiCol_WindowBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_PopupBg] = ImVec4(0.97f, 0.97f, 0.97f, 0.97f);
    c[ImGuiCol_Border] = ImVec4(0.55f, 0.57f, 0.60f, 0.6f);
    c[ImGuiCol_FrameBg] = ImVec4(1, 1, 1, 1);
    c[ImGuiCol_FrameBgHovered] = ImVec4(1, 1, 1, 1);
    c[ImGuiCol_FrameBgActive] = ImVec4(1, 1, 1, 1);
    c[ImGuiCol_Header] = ImVec4(0.24f, 0.51f, 0.88f, 1);
    c[ImGuiCol_HeaderHovered] = ImVec4(0.24f, 0.51f, 0.88f, 1);
    c[ImGuiCol_HeaderActive] = ImVec4(0.18f, 0.42f, 0.80f, 1);
    c[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0.04f);
    c[ImGuiCol_ScrollbarGrab] = ImVec4(0.45f, 0.47f, 0.50f, 0.55f);
    c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.35f, 0.37f, 0.40f, 0.7f);
    c[ImGuiCol_ScrollbarGrabActive] = ImVec4(0.25f, 0.27f, 0.30f, 0.8f);
    c[ImGuiCol_SliderGrab] = ImVec4(0.24f, 0.51f, 0.88f, 1);
    c[ImGuiCol_SliderGrabActive] = ImVec4(0.18f, 0.42f, 0.80f, 1);
    c[ImGuiCol_CheckMark] = ImVec4(0.16f, 0.40f, 0.78f, 1);
    c[ImGuiCol_Separator] = ImVec4(0.6f, 0.62f, 0.65f, 0.6f);
    c[ImGuiCol_TextSelectedBg] = ImVec4(0.55f, 0.72f, 0.95f, 0.6f);
    c[ImGuiCol_ModalWindowDimBg] = ImVec4(0.05f, 0.06f, 0.08f, 0.45f);
    c[ImGuiCol_NavCursor] = ImVec4(0.24f, 0.51f, 0.88f, 0.0f);
    c[ImGuiCol_Button] = ImVec4(0.92f, 0.92f, 0.92f, 1);
    c[ImGuiCol_ButtonHovered] = ImVec4(0.86f, 0.88f, 0.92f, 1);
    c[ImGuiCol_ButtonActive] = ImVec4(0.78f, 0.80f, 0.85f, 1);

    upload(Tex::Linen, makeLinen(256, 256), 256, 256);
    upload(Tex::Metal, makeMetal(512, 128), 512, 128);
    upload(Tex::Leather, makeLeather(256, 256), 256, 256);
    upload(Tex::Paper, makePaper(256, 256), 256, 256);
    upload(Tex::Pillow, makePillow(64, 64), 64, 64);
}

// ---- primitives ----------------------------------------------------------------------------

void gradientRect(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 top, ImU32 bottom, float rounding, ImDrawFlags flags) {
    int v0 = dl->VtxBuffer.Size;
    dl->AddRectFilled(a, b, IM_COL32_WHITE, rounding, flags);
    shadeVertical(dl, v0, dl->VtxBuffer.Size, a.y, b.y, top, bottom);
}

void tile(ImDrawList* dl, Tex t, ImVec2 a, ImVec2 b, ImU32 tint, float scale) {
    const auto& info = texture(t);
    if (info.id == ImTextureID_Invalid) return;
    float tw = info.size.x * scale, th = info.size.y * scale;
    dl->PushClipRect(a, b, true);
    for (float y = a.y; y < b.y; y += th)
        for (float x = a.x; x < b.x; x += tw) dl->AddImage(info.id, ImVec2(x, y), ImVec2(x + tw, y + th), ImVec2(0, 0), ImVec2(1, 1), tint);
    dl->PopClipRect();
}

void shadow(ImDrawList* dl, ImVec2 a, ImVec2 b, float rounding, float radius, float alpha, ImVec2 off) {
    const int steps = std::max(3, static_cast<int>(radius));
    for (int i = steps; i >= 1; --i) {
        float e = radius * i / steps;
        float k = 1.0f - static_cast<float>(i) / (steps + 1);
        int al = static_cast<int>(255 * alpha * k * k / steps * 2.2f);
        dl->AddRectFilled(ImVec2(a.x - e + off.x, a.y - e + off.y), ImVec2(b.x + e + off.x, b.y + e + off.y),
                          IM_COL32(0, 0, 0, std::clamp(al, 0, 255)), rounding + e);
    }
}

void insetWell(ImDrawList* dl, ImVec2 a, ImVec2 b, float rounding, ImU32 fill, bool dark) {
    // highlight under the well, as if cut into the surface
    dl->AddRect(ImVec2(a.x, a.y + 1), ImVec2(b.x, b.y + 1), dark ? IM_COL32(255, 255, 255, 28) : IM_COL32(255, 255, 255, 170),
                rounding);
    dl->AddRectFilled(a, b, fill, rounding);
    // inner shadow along the top edge
    float h = std::min(5.0f, (b.y - a.y) * 0.5f);
    dl->PushClipRect(a, b, true);
    gradientRect(dl, a, ImVec2(b.x, a.y + h), IM_COL32(0, 0, 0, dark ? 110 : 55), IM_COL32(0, 0, 0, 0), rounding,
                 ImDrawFlags_RoundTop);
    dl->PopClipRect();
    dl->AddRect(a, b, dark ? IM_COL32(0, 0, 0, 160) : IM_COL32(60, 64, 70, 120), rounding);
}

void gloss(ImDrawList* dl, ImVec2 a, ImVec2 b, float rounding, float strength) {
    float mid = a.y + (b.y - a.y) * 0.5f;
    int top = static_cast<int>(255 * strength), low = static_cast<int>(255 * strength * 0.25f);
    gradientRect(dl, ImVec2(a.x + 1, a.y + 1), ImVec2(b.x - 1, mid), IM_COL32(255, 255, 255, top),
                 IM_COL32(255, 255, 255, low), std::max(0.0f, rounding - 1), ImDrawFlags_RoundTop);
}

void stitches(ImDrawList* dl, ImVec2 a, ImVec2 b, float rounding, ImU32 col, float dash, float gap) {
    dl->PathRect(a, b, rounding);
    std::vector<ImVec2> pts(dl->_Path.Data, dl->_Path.Data + dl->_Path.Size);
    dl->PathClear();
    if (pts.size() < 2) return;
    pts.push_back(pts.front());
    float phase = 0;  // distance into the current dash+gap period
    for (size_t i = 1; i < pts.size(); ++i) {
        ImVec2 p0 = pts[i - 1], p1 = pts[i];
        ImVec2 d(p1.x - p0.x, p1.y - p0.y);
        float len = std::sqrt(d.x * d.x + d.y * d.y);
        if (len < 1e-3f) continue;
        ImVec2 u(d.x / len, d.y / len);
        float t = 0;
        while (t < len) {
            float period = dash + gap;
            float inDash = phase < dash;
            float remain = (inDash ? dash : period) - phase;
            float step = std::min(remain, len - t);
            if (inDash) {
                ImVec2 s(p0.x + u.x * t, p0.y + u.y * t), e(p0.x + u.x * (t + step), p0.y + u.y * (t + step));
                dl->AddLine(ImVec2(s.x, s.y + 1), ImVec2(e.x, e.y + 1), IM_COL32(0, 0, 0, 90), 1.6f);
                dl->AddLine(s, e, col, 1.6f);
            }
            t += step;
            phase += step;
            if (phase >= period) phase -= period;
        }
    }
}

ImVec2 measure(ImFont* font, float size, const char* s, const char* end) {
    return font->CalcTextSizeA(size, FLT_MAX, 0.0f, s, end);
}

void text(ImDrawList* dl, ImFont* font, float size, ImVec2 pos, ImU32 col, const char* s, const char* end) {
    dl->AddText(font, size, ImVec2(std::round(pos.x), std::round(pos.y)), col, s, end);
}

void embossed(ImDrawList* dl, ImFont* font, float size, ImVec2 pos, ImU32 col, const char* s, bool onDark) {
    if (onDark) text(dl, font, size, ImVec2(pos.x, pos.y - 1), IM_COL32(0, 0, 0, 150), s);
    else text(dl, font, size, ImVec2(pos.x, pos.y + 1), IM_COL32(255, 255, 255, 170), s);
    text(dl, font, size, pos, col, s);
}

void textClipped(ImDrawList* dl, ImFont* font, float size, ImVec2 pos, float maxWidth, ImU32 col, const char* s) {
    if (maxWidth <= 4) return;
    ImVec2 full = measure(font, size, s);
    if (full.x <= maxWidth) {
        text(dl, font, size, pos, col, s);
        return;
    }
    // Middle ellipsis keeps both the start and the extension visible, like Finder.
    const char* ell = "…";
    float ellW = measure(font, size, ell).x;
    size_t n = std::strlen(s);
    size_t keepHead = n / 2, keepTail = n - keepHead;
    std::string out;
    while (keepHead + keepTail > 1) {
        if (keepHead >= keepTail) --keepHead;
        else --keepTail;
        // do not cut inside a UTF-8 sequence
        while (keepHead > 0 && (static_cast<unsigned char>(s[keepHead]) & 0xC0) == 0x80) --keepHead;
        while (keepTail > 0 && (static_cast<unsigned char>(s[n - keepTail]) & 0xC0) == 0x80) --keepTail;
        float w = measure(font, size, s, s + keepHead).x + ellW + measure(font, size, s + n - keepTail).x;
        if (w <= maxWidth) break;
    }
    out.assign(s, keepHead);
    out += ell;
    out.append(s + n - keepTail, keepTail);
    text(dl, font, size, pos, col, out.c_str());
}

// ---- surfaces ------------------------------------------------------------------------------

void metalPanel(ImDrawList* dl, ImVec2 a, ImVec2 b, bool unifiedTop) {
    tile(dl, Tex::Metal, a, b, IM_COL32_WHITE, 0.5f);
    gradientRect(dl, a, b, IM_COL32(255, 255, 255, unifiedTop ? 60 : 30), IM_COL32(0, 0, 0, 38));
    dl->AddLine(ImVec2(a.x, a.y + 0.5f), ImVec2(b.x, a.y + 0.5f), IM_COL32(255, 255, 255, 150));
    dl->AddLine(ImVec2(a.x, b.y - 0.5f), ImVec2(b.x, b.y - 0.5f), IM_COL32(70, 70, 74, 255));
}

void linenPanel(ImDrawList* dl, ImVec2 a, ImVec2 b) {
    tile(dl, Tex::Linen, a, b, IM_COL32_WHITE, 0.5f);
    // vignette
    float h = (b.y - a.y) * 0.25f;
    gradientRect(dl, a, ImVec2(b.x, a.y + h), IM_COL32(0, 0, 0, 70), IM_COL32(0, 0, 0, 0));
    gradientRect(dl, ImVec2(a.x, b.y - h), b, IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 80));
}

void leatherCard(ImDrawList* dl, ImVec2 a, ImVec2 b, float rounding) {
    shadow(dl, a, b, rounding, 14, 0.55f, ImVec2(0, 6));
    dl->AddRectFilled(a, b, IM_COL32(70, 42, 24, 255), rounding);
    dl->PushClipRect(ImVec2(a.x + 1, a.y + 1), ImVec2(b.x - 1, b.y - 1), true);
    // texture, clipped to the rounded shape by drawing it into a rounded image
    const auto& t = texture(Tex::Leather);
    float tw = t.size.x * 0.5f, th = t.size.y * 0.5f;
    for (float y = a.y; y < b.y; y += th)
        for (float x = a.x; x < b.x; x += tw) {
            ImVec2 p0(x, y), p1(std::min(x + tw, b.x), std::min(y + th, b.y));
            ImVec2 uv1((p1.x - p0.x) / tw, (p1.y - p0.y) / th);
            ImDrawFlags corners = 0;
            if (x == a.x && y == a.y) corners |= ImDrawFlags_RoundTopLeft;
            if (p1.x >= b.x && y == a.y) corners |= ImDrawFlags_RoundTopRight;
            if (x == a.x && p1.y >= b.y) corners |= ImDrawFlags_RoundBottomLeft;
            if (p1.x >= b.x && p1.y >= b.y) corners |= ImDrawFlags_RoundBottomRight;
            dl->AddImageRounded(t.id, p0, p1, ImVec2(0, 0), uv1, IM_COL32_WHITE, corners ? rounding : 0,
                                corners ? corners : ImDrawFlags_RoundNone);
        }
    dl->PopClipRect();
    gradientRect(dl, a, b, IM_COL32(255, 230, 200, 40), IM_COL32(0, 0, 0, 70), rounding);
    dl->AddRect(a, b, IM_COL32(40, 22, 10, 255), rounding, 1.5f, 0);
    dl->AddRect(ImVec2(a.x + 1.5f, a.y + 1.5f), ImVec2(b.x - 1.5f, b.y - 1.5f), IM_COL32(255, 220, 180, 40), rounding - 1);
    stitches(dl, ImVec2(a.x + 9, a.y + 9), ImVec2(b.x - 9, b.y - 9), std::max(2.0f, rounding - 7),
             IM_COL32(238, 214, 170, 210));
}

void paperCard(ImDrawList* dl, ImVec2 a, ImVec2 b, float rounding) {
    shadow(dl, a, b, rounding, 5, 0.25f, ImVec2(0, 2));
    dl->AddRectFilled(a, b, IM_COL32(251, 249, 244, 255), rounding);
    dl->PushClipRect(a, b, true);
    tile(dl, Tex::Paper, a, b, IM_COL32(255, 255, 255, 255), 0.5f);
    dl->PopClipRect();
    dl->AddRect(a, b, IM_COL32(170, 165, 150, 160), rounding);
}

void sourceListBackground(ImDrawList* dl, ImVec2 a, ImVec2 b) {
    gradientRect(dl, a, b, IM_COL32(226, 232, 239, 255), IM_COL32(209, 217, 226, 255));
    dl->AddLine(ImVec2(b.x - 0.5f, a.y), ImVec2(b.x - 0.5f, b.y), IM_COL32(160, 168, 178, 255));
}

void lcdPanel(ImDrawList* dl, ImVec2 a, ImVec2 b) {
    float r = 6;
    dl->AddRectFilled(ImVec2(a.x, a.y + 1), ImVec2(b.x, b.y + 1), IM_COL32(255, 255, 255, 140), r);
    dl->AddRectFilled(a, b, IM_COL32(96, 100, 92, 255), r);
    gradientRect(dl, ImVec2(a.x + 1, a.y + 1), ImVec2(b.x - 1, b.y - 1), IM_COL32(236, 240, 222, 255),
                 IM_COL32(206, 214, 188, 255), r - 1);
    dl->PushClipRect(a, b, true);
    gradientRect(dl, ImVec2(a.x + 1, a.y + 1), ImVec2(b.x - 1, a.y + 6), IM_COL32(0, 0, 0, 50), IM_COL32(0, 0, 0, 0),
                 r - 1, ImDrawFlags_RoundTop);
    dl->PopClipRect();
}

void cushion(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 base) {
    dl->AddRectFilled(a, b, base);
    const auto& p = texture(Tex::Pillow);
    if (b.x - a.x >= 3 && b.y - a.y >= 3) dl->AddImage(p.id, a, b);
}

// ---- controls ------------------------------------------------------------------------------

namespace {

struct LookColors {
    ImU32 top, bottom, border, text;
    bool lightText;
    float rounding;  // <0 = capsule
};

LookColors lookColors(Look l) {
    switch (l) {
        case Look::Aqua: return {IM_COL32(128, 186, 250, 255), IM_COL32(36, 120, 224, 255), IM_COL32(28, 82, 160, 255), IM_COL32_WHITE, true, -1};
        case Look::Graphite: return {IM_COL32(200, 206, 215, 255), IM_COL32(124, 134, 150, 255), IM_COL32(88, 96, 110, 255), IM_COL32_WHITE, true, -1};
        case Look::Red: return {IM_COL32(246, 136, 124, 255), IM_COL32(204, 46, 34, 255), IM_COL32(130, 28, 20, 255), IM_COL32_WHITE, true, -1};
        case Look::Green: return {IM_COL32(160, 222, 120, 255), IM_COL32(62, 154, 31, 255), IM_COL32(40, 100, 20, 255), IM_COL32_WHITE, true, -1};
        case Look::Leather: return {IM_COL32(150, 102, 66, 255), IM_COL32(92, 56, 32, 255), IM_COL32(50, 28, 14, 255), IM_COL32(250, 236, 210, 255), true, 6};
        case Look::Metal:
        default: return {IM_COL32(252, 252, 252, 255), IM_COL32(208, 208, 210, 255), IM_COL32(128, 130, 134, 255), IM_COL32(34, 34, 36, 255), false, 5};
    }
}

}  // namespace

bool button(const char* id, const char* label, ImVec2 size, Look look, bool enabled, int iconIdx) {
    ImGui::PushID(id);
    ImVec2 a = ImGui::GetCursorScreenPos();
    bool clicked = ImGui::InvisibleButton("##b", size) && enabled;
    bool hovered = enabled && ImGui::IsItemHovered();
    bool held = enabled && ImGui::IsItemActive();
    ImGui::PopID();
    ImVec2 b(a.x + size.x, a.y + size.y);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    LookColors c = lookColors(look);
    float r = c.rounding < 0 ? size.y * 0.5f : c.rounding;
    int alpha = enabled ? 255 : 110;
    auto A = [&](ImU32 col) { return withAlpha(col, ((col >> IM_COL32_A_SHIFT) & 0xFF) * alpha / 255); };

    dl->AddRectFilled(ImVec2(a.x, a.y + 1), ImVec2(b.x, b.y + 1), A(IM_COL32(255, 255, 255, 120)), r);  // bevel highlight below
    dl->AddRectFilled(a, b, A(c.border), r);
    ImU32 top = c.top, bot = c.bottom;
    if (held) { std::swap(top, bot); top = darken(top, 0.12f); bot = darken(bot, 0.05f); }
    else if (hovered) { top = lighten(top, 0.08f); bot = lighten(bot, 0.06f); }
    gradientRect(dl, ImVec2(a.x + 1, a.y + 1), ImVec2(b.x - 1, b.y - 1), A(top), A(bot), std::max(0.0f, r - 1));
    if (!held) gloss(dl, ImVec2(a.x + 1, a.y + 1), ImVec2(b.x - 1, b.y - 1), r - 1, look == Look::Metal ? 0.35f : 0.5f);
    else gradientRect(dl, ImVec2(a.x + 1, a.y + 1), ImVec2(b.x - 1, a.y + 5), A(IM_COL32(0, 0, 0, 60)), A(IM_COL32(0, 0, 0, 0)), r - 1, ImDrawFlags_RoundTop);

    ImFont* f = fonts.bold;
    float fs = 13.0f;
    ImVec2 ts = label && *label ? measure(f, fs, label) : ImVec2(0, 0);
    float iconW = iconIdx >= 0 ? 16.0f : 0.0f;
    float gap = (iconW > 0 && ts.x > 0) ? 6.0f : 0.0f;
    float total = iconW + gap + ts.x;
    float x = a.x + (size.x - total) * 0.5f;
    float cy = a.y + size.y * 0.5f;
    ImU32 tc = A(c.text);
    if (iconIdx >= 0) {
        if (c.lightText) icon(dl, static_cast<Icon>(iconIdx), ImVec2(x + 8, cy - 1), 15, A(IM_COL32(0, 0, 0, 90)));
        icon(dl, static_cast<Icon>(iconIdx), ImVec2(x + 8, cy), 15, tc);
    }
    if (ts.x > 0) {
        ImVec2 tp(x + iconW + gap, cy - ts.y * 0.5f);
        if (c.lightText) text(dl, f, fs, ImVec2(tp.x, tp.y - 1), A(IM_COL32(0, 0, 0, 100)), label);
        else text(dl, f, fs, ImVec2(tp.x, tp.y + 1), A(IM_COL32(255, 255, 255, 200)), label);
        text(dl, f, fs, tp, tc, label);
    }
    if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Arrow);
    return clicked;
}

bool checkbox(const char* id, bool* v) {
    ImGui::PushID(id);
    ImVec2 a = ImGui::GetCursorScreenPos();
    float s = 14;
    ImVec2 pad(0, (ImGui::GetFrameHeight() - s) * 0.5f);
    ImGui::InvisibleButton("##c", ImVec2(s, ImGui::GetFrameHeight()));
    bool clicked = ImGui::IsItemClicked();
    ImGui::PopID();
    if (clicked) *v = !*v;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p0(a.x, a.y + pad.y), p1(a.x + s, a.y + pad.y + s);
    dl->AddRectFilled(ImVec2(p0.x, p0.y + 1), ImVec2(p1.x, p1.y + 1), IM_COL32(255, 255, 255, 150), 3);
    if (*v) {
        dl->AddRectFilled(p0, p1, IM_COL32(28, 82, 160, 255), 3);
        gradientRect(dl, ImVec2(p0.x + 1, p0.y + 1), ImVec2(p1.x - 1, p1.y - 1), IM_COL32(128, 186, 250, 255), IM_COL32(36, 120, 224, 255), 2);
        gloss(dl, ImVec2(p0.x + 1, p0.y + 1), ImVec2(p1.x - 1, p1.y - 1), 2, 0.4f);
        ImVec2 c1(p0.x + 3.2f, p0.y + 7.2f), c2(p0.x + 6, p0.y + 10.2f), c3(p0.x + 11, p0.y + 3.6f);
        dl->AddLine(c1, c2, IM_COL32_WHITE, 2.0f);
        dl->AddLine(c2, c3, IM_COL32_WHITE, 2.0f);
    } else {
        dl->AddRectFilled(p0, p1, IM_COL32(128, 130, 134, 255), 3);
        gradientRect(dl, ImVec2(p0.x + 1, p0.y + 1), ImVec2(p1.x - 1, p1.y - 1), IM_COL32(250, 250, 250, 255), IM_COL32(214, 214, 216, 255), 2);
    }
    return clicked;
}

bool segmented(const char* id, const char* const* labels, int count, int* current, float height) {
    ImGui::PushID(id);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImFont* f = fonts.bold;
    std::vector<float> widths(count);
    float total = 0;
    for (int i = 0; i < count; ++i) total += widths[i] = measure(f, 12, labels[i]).x + 22;
    ImVec2 a = ImGui::GetCursorScreenPos();
    ImVec2 b(a.x + total, a.y + height);
    float r = 5;
    dl->AddRectFilled(ImVec2(a.x, a.y + 1), ImVec2(b.x, b.y + 1), IM_COL32(255, 255, 255, 120), r);
    dl->AddRectFilled(a, b, IM_COL32(128, 130, 134, 255), r);
    bool changed = false;
    float x = a.x;
    for (int i = 0; i < count; ++i) {
        ImVec2 s0(x + (i == 0 ? 1 : 0), a.y + 1), s1(x + widths[i] - (i == count - 1 ? 1 : 0), b.y - 1);
        ImGui::SetCursorScreenPos(ImVec2(x, a.y));
        ImGui::PushID(i);
        if (ImGui::InvisibleButton("##s", ImVec2(widths[i], height)) && *current != i) {
            *current = i;
            changed = true;
        }
        bool hov = ImGui::IsItemHovered();
        ImGui::PopID();
        ImDrawFlags corners = (i == 0 ? ImDrawFlags_RoundLeft : 0) | (i == count - 1 ? ImDrawFlags_RoundRight : 0);
        if (!corners) corners = ImDrawFlags_RoundNone;
        bool sel = *current == i;
        if (sel) {
            gradientRect(dl, s0, s1, IM_COL32(120, 128, 140, 255), IM_COL32(160, 168, 180, 255), r - 1, corners);
            gradientRect(dl, s0, ImVec2(s1.x, s0.y + 5), IM_COL32(0, 0, 0, 70), IM_COL32(0, 0, 0, 0), r - 1, corners & ImDrawFlags_RoundTop);
        } else {
            gradientRect(dl, s0, s1, hov ? IM_COL32(255, 255, 255, 255) : IM_COL32(250, 250, 250, 255), IM_COL32(212, 212, 214, 255), r - 1, corners);
        }
        if (i > 0) dl->AddLine(ImVec2(x, a.y + 1), ImVec2(x, b.y - 1), IM_COL32(128, 130, 134, 255));
        ImVec2 ts = measure(f, 12, labels[i]);
        ImVec2 tp(x + (widths[i] - ts.x) * 0.5f, a.y + (height - ts.y) * 0.5f);
        if (sel) {
            text(dl, f, 12, ImVec2(tp.x, tp.y - 1), IM_COL32(0, 0, 0, 110), labels[i]);
            text(dl, f, 12, tp, IM_COL32_WHITE, labels[i]);
        } else {
            text(dl, f, 12, ImVec2(tp.x, tp.y + 1), IM_COL32(255, 255, 255, 200), labels[i]);
            text(dl, f, 12, tp, IM_COL32(40, 40, 44, 255), labels[i]);
        }
        x += widths[i];
    }
    ImGui::SetCursorScreenPos(a);
    ImGui::Dummy(ImVec2(total, height));
    ImGui::PopID();
    return changed;
}

bool searchField(const char* id, char* buf, size_t bufSize, float width, const char* placeholder) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float h = 22;
    ImVec2 a = ImGui::GetCursorScreenPos();
    ImVec2 b(a.x + width, a.y + h);
    insetWell(dl, a, b, h * 0.5f, IM_COL32(255, 255, 255, 255));
    icon(dl, IconSearch, ImVec2(a.x + 12, a.y + h * 0.5f), 12, IM_COL32(110, 114, 120, 255));
    ImGui::SetCursorScreenPos(ImVec2(a.x + 22, a.y + 1));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(2, 3));
    ImGui::PushItemWidth(width - 30);
    bool changed = ImGui::InputText(id, buf, bufSize);
    ImGui::PopItemWidth();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    if (!buf[0] && !ImGui::IsItemActive())
        text(dl, fonts.regular, 12, ImVec2(a.x + 24, a.y + 4), IM_COL32(150, 152, 158, 255), placeholder);
    if (buf[0]) {
        ImVec2 c(b.x - 11, a.y + h * 0.5f);
        dl->AddCircleFilled(c, 6, IM_COL32(170, 172, 178, 255));
        dl->AddLine(ImVec2(c.x - 2.5f, c.y - 2.5f), ImVec2(c.x + 2.5f, c.y + 2.5f), IM_COL32_WHITE, 1.5f);
        dl->AddLine(ImVec2(c.x - 2.5f, c.y + 2.5f), ImVec2(c.x + 2.5f, c.y - 2.5f), IM_COL32_WHITE, 1.5f);
        if (ImGui::IsMouseClicked(0) && ImGui::IsMouseHoveringRect(ImVec2(c.x - 7, c.y - 7), ImVec2(c.x + 7, c.y + 7))) {
            buf[0] = 0;
            changed = true;
        }
    }
    ImGui::SetCursorScreenPos(a);
    ImGui::Dummy(ImVec2(width, h));
    return changed;
}

void progressBar(ImDrawList* dl, ImVec2 a, ImVec2 b, float fraction, bool indeterminate, float time) {
    float r = (b.y - a.y) * 0.5f;
    insetWell(dl, a, b, r, IM_COL32(232, 234, 236, 255));
    float f = indeterminate ? 1.0f : std::clamp(fraction, 0.0f, 1.0f);
    ImVec2 fe(a.x + (b.x - a.x) * f, b.y);
    if (fe.x - a.x < r * 2) fe.x = a.x + r * 2;
    ImVec2 fa(a.x + 1, a.y + 1), fb(fe.x - 1, b.y - 1);
    gradientRect(dl, fa, fb, IM_COL32(128, 186, 250, 255), IM_COL32(36, 120, 224, 255), r - 1);
    // barber-pole stripes
    dl->PushClipRect(fa, fb, true);
    float stripe = 10, off = std::fmod(time * 24.0f, stripe * 2);
    for (float x = fa.x - (b.y - a.y) - stripe * 2 + off; x < fb.x; x += stripe * 2) {
        dl->AddQuadFilled(ImVec2(x, fb.y), ImVec2(x + stripe, fb.y), ImVec2(x + stripe + (fb.y - fa.y), fa.y),
                          ImVec2(x + (fb.y - fa.y), fa.y), IM_COL32(255, 255, 255, 45));
    }
    dl->PopClipRect();
    gloss(dl, fa, fb, r - 1, 0.55f);
}

void sizeBar(ImDrawList* dl, ImVec2 a, ImVec2 b, float fraction, ImU32 color) {
    float r = 3;
    dl->AddRectFilled(a, b, IM_COL32(0, 0, 0, 22), r);
    dl->AddRect(a, b, IM_COL32(0, 0, 0, 40), r);
    float w = (b.x - a.x - 2) * std::clamp(fraction, 0.0f, 1.0f);
    if (w < 1) return;
    ImVec2 fa(a.x + 1, a.y + 1), fb(a.x + 1 + w, b.y - 1);
    gradientRect(dl, fa, fb, lighten(color, 0.35f), darken(color, 0.08f), r - 1);
    gloss(dl, fa, fb, r - 1, 0.35f);
}

float badge(ImDrawList* dl, ImVec2 rc, const char* s, ImU32 fill) {
    ImFont* f = fonts.bold;
    ImVec2 ts = measure(f, 11, s);
    float h = 16, w = std::max(h, ts.x + 12);
    ImVec2 a(rc.x - w, rc.y - h * 0.5f), b(rc.x, rc.y + h * 0.5f);
    dl->AddRectFilled(ImVec2(a.x, a.y + 1), ImVec2(b.x, b.y + 1), IM_COL32(255, 255, 255, 120), h * 0.5f);
    gradientRect(dl, a, b, lighten(fill, 0.1f), darken(fill, 0.1f), h * 0.5f);
    text(dl, f, 11, ImVec2(a.x + (w - ts.x) * 0.5f, a.y + (h - ts.y) * 0.5f), IM_COL32_WHITE, s);
    return w;
}

void pill(ImDrawList* dl, ImVec2 pos, const char* s, ImU32 fill, float* outWidth) {
    ImFont* f = fonts.bold;
    ImVec2 ts = measure(f, 11, s);
    float h = 17, w = ts.x + 14;
    ImVec2 a = pos, b(pos.x + w, pos.y + h);
    dl->AddRectFilled(ImVec2(a.x, a.y + 1), ImVec2(b.x, b.y + 1), IM_COL32(255, 255, 255, 140), h * 0.5f);
    dl->AddRectFilled(a, b, darken(fill, 0.35f), h * 0.5f);
    gradientRect(dl, ImVec2(a.x + 1, a.y + 1), ImVec2(b.x - 1, b.y - 1), lighten(fill, 0.25f), fill, h * 0.5f - 1);
    gloss(dl, ImVec2(a.x + 1, a.y + 1), ImVec2(b.x - 1, b.y - 1), h * 0.5f - 1, 0.45f);
    text(dl, f, 11, ImVec2(a.x + 7, a.y + (h - ts.y) * 0.5f - 1), IM_COL32(0, 0, 0, 90), s);
    text(dl, f, 11, ImVec2(a.x + 7, a.y + (h - ts.y) * 0.5f), IM_COL32_WHITE, s);
    if (outWidth) *outWidth = w;
}

void hud(const char* message, float alpha) {
    if (alpha <= 0.01f) return;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    ImVec2 vs = ImGui::GetMainViewport()->Size;
    ImVec2 ts = measure(fonts.bold, 14, message);
    ImVec2 a((vs.x - ts.x) * 0.5f - 22, vs.y - 120), b((vs.x + ts.x) * 0.5f + 22, vs.y - 120 + ts.y + 24);
    int al = static_cast<int>(alpha * 255);
    dl->AddRectFilled(a, b, IM_COL32(10, 10, 12, al * 190 / 255), 12);
    dl->AddRect(a, b, IM_COL32(255, 255, 255, al * 60 / 255), 12);
    text(dl, fonts.bold, 14, ImVec2(a.x + 22, a.y + 12), IM_COL32(255, 255, 255, al), message);
}

// ---- icons ---------------------------------------------------------------------------------

void icon(ImDrawList* dl, Icon i, ImVec2 c, float s, ImU32 col) {
    float h = s * 0.5f, t = std::max(1.4f, s / 9.0f);
    switch (i) {
        case IconBack:
            dl->AddPolyline(std::array<ImVec2, 3>{ImVec2(c.x + h * 0.35f, c.y - h * 0.7f), ImVec2(c.x - h * 0.35f, c.y), ImVec2(c.x + h * 0.35f, c.y + h * 0.7f)}.data(), 3, col, t * 1.3f);
            break;
        case IconForward:
            dl->AddPolyline(std::array<ImVec2, 3>{ImVec2(c.x - h * 0.35f, c.y - h * 0.7f), ImVec2(c.x + h * 0.35f, c.y), ImVec2(c.x - h * 0.35f, c.y + h * 0.7f)}.data(), 3, col, t * 1.3f);
            break;
        case IconUp:
            dl->AddLine(ImVec2(c.x, c.y + h * 0.75f), ImVec2(c.x, c.y - h * 0.6f), col, t * 1.2f);
            dl->AddPolyline(std::array<ImVec2, 3>{ImVec2(c.x - h * 0.55f, c.y - h * 0.05f), ImVec2(c.x, c.y - h * 0.7f), ImVec2(c.x + h * 0.55f, c.y - h * 0.05f)}.data(), 3, col, t * 1.2f);
            break;
        case IconSearch:
            dl->AddCircle(ImVec2(c.x - h * 0.15f, c.y - h * 0.15f), h * 0.55f, col, 16, t);
            dl->AddLine(ImVec2(c.x + h * 0.25f, c.y + h * 0.25f), ImVec2(c.x + h * 0.8f, c.y + h * 0.8f), col, t * 1.4f);
            break;
        case IconTrash: {
            dl->AddLine(ImVec2(c.x - h * 0.8f, c.y - h * 0.55f), ImVec2(c.x + h * 0.8f, c.y - h * 0.55f), col, t);
            dl->AddRect(ImVec2(c.x - h * 0.25f, c.y - h * 0.85f), ImVec2(c.x + h * 0.25f, c.y - h * 0.55f), col, 1, t, 0);
            ImVec2 q[4] = {ImVec2(c.x - h * 0.62f, c.y - h * 0.45f), ImVec2(c.x + h * 0.62f, c.y - h * 0.45f), ImVec2(c.x + h * 0.48f, c.y + h * 0.85f), ImVec2(c.x - h * 0.48f, c.y + h * 0.85f)};
            dl->AddPolyline(q, 4, col, t, ImDrawFlags_Closed);
            for (float k : {-0.22f, 0.0f, 0.22f}) dl->AddLine(ImVec2(c.x + h * k, c.y - h * 0.2f), ImVec2(c.x + h * k * 0.85f, c.y + h * 0.6f), col, t * 0.8f);
            break;
        }
        case IconSparkle: {
            auto star = [&](ImVec2 p, float r) {
                ImVec2 pts[8];
                for (int k = 0; k < 8; ++k) {
                    float ang = k * 3.14159f / 4 - 3.14159f / 2;
                    float rr = (k % 2 == 0) ? r : r * 0.28f;
                    pts[k] = ImVec2(p.x + std::cos(ang) * rr, p.y + std::sin(ang) * rr);
                }
                dl->AddConvexPolyFilled(pts, 8, col);
            };
            star(ImVec2(c.x - h * 0.15f, c.y + h * 0.1f), h * 0.8f);
            star(ImVec2(c.x + h * 0.6f, c.y - h * 0.6f), h * 0.35f);
            break;
        }
        case IconCode:
            dl->AddPolyline(std::array<ImVec2, 3>{ImVec2(c.x - h * 0.35f, c.y - h * 0.55f), ImVec2(c.x - h * 0.85f, c.y), ImVec2(c.x - h * 0.35f, c.y + h * 0.55f)}.data(), 3, col, t);
            dl->AddPolyline(std::array<ImVec2, 3>{ImVec2(c.x + h * 0.35f, c.y - h * 0.55f), ImVec2(c.x + h * 0.85f, c.y), ImVec2(c.x + h * 0.35f, c.y + h * 0.55f)}.data(), 3, col, t);
            dl->AddLine(ImVec2(c.x + h * 0.15f, c.y - h * 0.75f), ImVec2(c.x - h * 0.15f, c.y + h * 0.75f), col, t);
            break;
        case IconCopies:
            dl->AddRect(ImVec2(c.x - h * 0.8f, c.y - h * 0.8f), ImVec2(c.x + h * 0.3f, c.y + h * 0.4f), col, 2, t, 0);
            dl->AddRectFilled(ImVec2(c.x - h * 0.3f, c.y - h * 0.3f), ImVec2(c.x + h * 0.8f, c.y + h * 0.85f), col, 2);
            break;
        case IconChart:
            dl->AddRectFilled(ImVec2(c.x - h * 0.8f, c.y + h * 0.15f), ImVec2(c.x - h * 0.4f, c.y + h * 0.8f), col, 1);
            dl->AddRectFilled(ImVec2(c.x - h * 0.2f, c.y - h * 0.2f), ImVec2(c.x + h * 0.2f, c.y + h * 0.8f), col, 1);
            dl->AddRectFilled(ImVec2(c.x + h * 0.4f, c.y - h * 0.75f), ImVec2(c.x + h * 0.8f, c.y + h * 0.8f), col, 1);
            break;
        case IconBig:
            dl->AddRectFilled(ImVec2(c.x - h * 0.85f, c.y + h * 0.1f), ImVec2(c.x - h * 0.1f, c.y + h * 0.85f), col, 1.5f);
            dl->AddRectFilled(ImVec2(c.x + h * 0.05f, c.y - h * 0.3f), ImVec2(c.x + h * 0.85f, c.y + h * 0.85f), col, 1.5f);
            dl->AddRect(ImVec2(c.x - h * 0.5f, c.y - h * 0.85f), ImVec2(c.x + h * 0.3f, c.y - h * 0.1f), col, 1.5f, t * 0.8f, 0);
            break;
        case IconBasket: {
            ImVec2 q[4] = {ImVec2(c.x - h * 0.9f, c.y - h * 0.2f), ImVec2(c.x + h * 0.9f, c.y - h * 0.2f), ImVec2(c.x + h * 0.65f, c.y + h * 0.8f), ImVec2(c.x - h * 0.65f, c.y + h * 0.8f)};
            dl->AddConvexPolyFilled(q, 4, col);
            dl->PathArcTo(ImVec2(c.x, c.y - h * 0.2f), h * 0.55f, 3.14159f, 2 * 3.14159f, 12);
            dl->PathStroke(col, t, 0);
            break;
        }
        case IconMap:
            dl->AddRectFilled(ImVec2(c.x - h * 0.85f, c.y - h * 0.85f), ImVec2(c.x + h * 0.05f, c.y + h * 0.85f), col, 1);
            dl->AddRectFilled(ImVec2(c.x + h * 0.2f, c.y - h * 0.85f), ImVec2(c.x + h * 0.85f, c.y + h * 0.05f), col, 1);
            dl->AddRectFilled(ImVec2(c.x + h * 0.2f, c.y + h * 0.2f), ImVec2(c.x + h * 0.85f, c.y + h * 0.85f), col, 1);
            break;
        case IconHome: {
            ImVec2 roof[3] = {ImVec2(c.x - h * 0.9f, c.y - h * 0.05f), ImVec2(c.x, c.y - h * 0.85f), ImVec2(c.x + h * 0.9f, c.y - h * 0.05f)};
            dl->AddPolyline(roof, 3, col, t * 1.2f, 0);
            dl->AddRectFilled(ImVec2(c.x - h * 0.6f, c.y - h * 0.1f), ImVec2(c.x + h * 0.6f, c.y + h * 0.85f), col, 1);
            break;
        }
        case IconDisk:
            dl->AddRect(ImVec2(c.x - h * 0.9f, c.y - h * 0.55f), ImVec2(c.x + h * 0.9f, c.y + h * 0.55f), col, 3, t, 0);
            dl->AddCircleFilled(ImVec2(c.x + h * 0.55f, c.y + h * 0.15f), t * 0.9f, col);
            break;
        case IconFolder: {
            ImVec2 p[6] = {ImVec2(c.x - h * 0.9f, c.y + h * 0.75f), ImVec2(c.x - h * 0.9f, c.y - h * 0.7f), ImVec2(c.x - h * 0.25f, c.y - h * 0.7f), ImVec2(c.x - h * 0.05f, c.y - h * 0.45f), ImVec2(c.x + h * 0.9f, c.y - h * 0.45f), ImVec2(c.x + h * 0.9f, c.y + h * 0.75f)};
            dl->AddPolyline(p, 6, col, t, ImDrawFlags_Closed);
            break;
        }
        case IconChooser:
            icon(dl, IconFolder, c, s, col);
            dl->AddLine(ImVec2(c.x - h * 0.35f, c.y + h * 0.15f), ImVec2(c.x + h * 0.35f, c.y + h * 0.15f), col, t);
            dl->AddLine(ImVec2(c.x, c.y - h * 0.2f), ImVec2(c.x, c.y + h * 0.5f), col, t);
            break;
        case IconFile: {
            ImVec2 p[5] = {ImVec2(c.x - h * 0.65f, c.y - h * 0.85f), ImVec2(c.x + h * 0.25f, c.y - h * 0.85f), ImVec2(c.x + h * 0.65f, c.y - h * 0.45f), ImVec2(c.x + h * 0.65f, c.y + h * 0.85f), ImVec2(c.x - h * 0.65f, c.y + h * 0.85f)};
            dl->AddPolyline(p, 5, col, t, ImDrawFlags_Closed);
            break;
        }
        case IconReveal:
            dl->AddCircle(c, h * 0.8f, col, 20, t);
            dl->AddLine(ImVec2(c.x - h * 0.35f, c.y), ImVec2(c.x + h * 0.35f, c.y), col, t);
            dl->AddPolyline(std::array<ImVec2, 3>{ImVec2(c.x + h * 0.05f, c.y - h * 0.3f), ImVec2(c.x + h * 0.38f, c.y), ImVec2(c.x + h * 0.05f, c.y + h * 0.3f)}.data(), 3, col, t);
            break;
        case IconWarning: {
            ImVec2 tri[3] = {ImVec2(c.x, c.y - h * 0.9f), ImVec2(c.x + h * 0.95f, c.y + h * 0.75f), ImVec2(c.x - h * 0.95f, c.y + h * 0.75f)};
            dl->AddConvexPolyFilled(tri, 3, col);
            dl->AddLine(ImVec2(c.x, c.y - h * 0.35f), ImVec2(c.x, c.y + h * 0.2f), IM_COL32(255, 255, 255, 230), t * 1.1f);
            dl->AddCircleFilled(ImVec2(c.x, c.y + h * 0.48f), t * 0.7f, IM_COL32(255, 255, 255, 230));
            break;
        }
        case IconStop:
            dl->AddRectFilled(ImVec2(c.x - h * 0.55f, c.y - h * 0.55f), ImVec2(c.x + h * 0.55f, c.y + h * 0.55f), col, 2);
            break;
        case IconRefresh:
            dl->PathArcTo(c, h * 0.7f, -0.3f, 4.6f, 16);
            dl->PathStroke(col, t * 1.1f, 0);
            {
                ImVec2 tip(c.x + std::cos(-0.3f) * h * 0.7f, c.y + std::sin(-0.3f) * h * 0.7f);
                ImVec2 tri[3] = {ImVec2(tip.x - h * 0.35f, tip.y - h * 0.05f), ImVec2(tip.x + h * 0.3f, tip.y - h * 0.15f), ImVec2(tip.x + h * 0.05f, tip.y + h * 0.4f)};
                dl->AddConvexPolyFilled(tri, 3, col);
            }
            break;
        default: break;
    }
}

void folderIcon(ImDrawList* dl, ImVec2 c, float s, bool package) {
    float h = s * 0.5f;
    if (package) {
        ImVec2 a(c.x - h * 0.8f, c.y - h * 0.8f), b(c.x + h * 0.8f, c.y + h * 0.8f);
        dl->AddRectFilled(ImVec2(a.x, a.y + 1), ImVec2(b.x, b.y + 1), IM_COL32(0, 0, 0, 50), h * 0.35f);
        gradientRect(dl, a, b, IM_COL32(190, 196, 206, 255), IM_COL32(120, 128, 142, 255), h * 0.35f);
        gloss(dl, a, b, h * 0.35f, 0.4f);
        dl->AddRect(a, b, IM_COL32(80, 86, 96, 255), h * 0.35f);
        dl->AddLine(ImVec2(c.x - h * 0.35f, c.y + h * 0.35f), ImVec2(c.x, c.y - h * 0.4f), IM_COL32_WHITE, 1.4f);
        dl->AddLine(ImVec2(c.x + h * 0.35f, c.y + h * 0.35f), ImVec2(c.x, c.y - h * 0.4f), IM_COL32_WHITE, 1.4f);
        dl->AddLine(ImVec2(c.x - h * 0.2f, c.y + h * 0.08f), ImVec2(c.x + h * 0.2f, c.y + h * 0.08f), IM_COL32_WHITE, 1.4f);
        return;
    }
    ImVec2 tabA(c.x - h * 0.9f, c.y - h * 0.72f), tabB(c.x - h * 0.15f, c.y - h * 0.4f);
    dl->AddRectFilled(tabA, ImVec2(tabB.x, tabB.y + 3), IM_COL32(74, 140, 214, 255), 2, ImDrawFlags_RoundTop);
    ImVec2 backA(c.x - h * 0.9f, c.y - h * 0.5f), backB(c.x + h * 0.9f, c.y + h * 0.75f);
    dl->AddRectFilled(backA, backB, IM_COL32(74, 140, 214, 255), 2);
    ImVec2 frontA(c.x - h * 0.9f, c.y - h * 0.3f), frontB(c.x + h * 0.9f, c.y + h * 0.78f);
    gradientRect(dl, frontA, frontB, IM_COL32(170, 212, 252, 255), IM_COL32(100, 170, 240, 255), 2);
    dl->AddLine(ImVec2(frontA.x + 1, frontA.y + 0.5f), ImVec2(frontB.x - 1, frontA.y + 0.5f), IM_COL32(230, 244, 255, 255));
    dl->AddRect(frontA, frontB, IM_COL32(60, 120, 190, 200), 2);
}

void fileIcon(ImDrawList* dl, ImVec2 c, float s, ImU32 band) {
    float h = s * 0.5f;
    float fold = h * 0.42f;
    ImVec2 a(c.x - h * 0.68f, c.y - h * 0.88f), b(c.x + h * 0.68f, c.y + h * 0.88f);
    ImVec2 body[5] = {a, ImVec2(b.x - fold, a.y), ImVec2(b.x, a.y + fold), b, ImVec2(a.x, b.y)};
    dl->AddConvexPolyFilled(body, 5, IM_COL32(252, 252, 252, 255));
    dl->AddRectFilled(ImVec2(a.x + 1, c.y - h * 0.05f), ImVec2(b.x - 1, c.y + h * 0.38f), band);
    dl->AddPolyline(body, 5, IM_COL32(130, 134, 140, 255), 1.0f, ImDrawFlags_Closed);
    ImVec2 corner[3] = {ImVec2(b.x - fold, a.y), ImVec2(b.x - fold, a.y + fold), ImVec2(b.x, a.y + fold)};
    dl->AddConvexPolyFilled(corner, 3, IM_COL32(210, 212, 216, 255));
    dl->AddPolyline(corner, 3, IM_COL32(130, 134, 140, 255), 1.0f, 0);
}

void driveIcon(ImDrawList* dl, ImVec2 c, float s) {
    float h = s * 0.5f;
    ImVec2 a(c.x - h, c.y - h * 0.55f), b(c.x + h, c.y + h * 0.55f);
    dl->AddRectFilled(ImVec2(a.x, a.y + 2), ImVec2(b.x, b.y + 2), IM_COL32(0, 0, 0, 50), 4);
    gradientRect(dl, a, b, IM_COL32(236, 238, 240, 255), IM_COL32(170, 174, 180, 255), 4);
    gloss(dl, a, b, 4, 0.5f);
    gradientRect(dl, ImVec2(a.x + 1, b.y - h * 0.3f), ImVec2(b.x - 1, b.y - 1), IM_COL32(120, 124, 130, 255), IM_COL32(90, 94, 100, 255), 3, ImDrawFlags_RoundBottom);
    dl->AddRect(a, b, IM_COL32(90, 94, 100, 255), 4);
    dl->AddCircleFilled(ImVec2(b.x - h * 0.25f, b.y - h * 0.15f), std::max(1.2f, h * 0.07f), IM_COL32(120, 230, 120, 255));
    for (float sx : {a.x + h * 0.15f, b.x - h * 0.15f}) dl->AddCircleFilled(ImVec2(sx, a.y + h * 0.18f), std::max(0.8f, h * 0.05f), IM_COL32(120, 124, 130, 255));
}

}  // namespace skin
