#include "ui_renderer.hpp"

#ifdef __SWITCH__
#include <switch.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace inputtest {

namespace {

constexpr float kTwoPi = 6.28318530717958647692f;

// High-contrast oscilloscope dark palette
constexpr SDL_Color kColBg          = { 13,  17,  23, 255 };
constexpr SDL_Color kColPanel       = { 22,  27,  36, 255 };
constexpr SDL_Color kColPanelAlt    = { 30,  37,  49, 255 };
constexpr SDL_Color kColBorder      = { 54,  65,  82, 255 };
constexpr SDL_Color kColText        = { 232, 238, 246, 255 };
constexpr SDL_Color kColMuted       = { 148, 163, 184, 255 };
constexpr SDL_Color kColAccent      = { 56,  189, 248, 255 };
constexpr SDL_Color kColAccentDim   = { 23,  89,  125, 255 };
constexpr SDL_Color kColGreen       = { 52,  211, 153, 255 };
constexpr SDL_Color kColYellow      = { 251, 191, 36,  255 };
constexpr SDL_Color kColOrange      = { 251, 146, 60,  255 };
constexpr SDL_Color kColRed         = { 248, 113, 113, 255 };
constexpr SDL_Color kColDeadzone    = { 251, 191, 36,  190 };
constexpr SDL_Color kColGrid        = { 42,  52,  68,  255 };

const char* severityLabel(DriftSeverity sev) noexcept {
    switch (sev) {
        case DriftSeverity::None:     return "OK (NONE)";
        case DriftSeverity::Mild:     return "LEVE (MILD)";
        case DriftSeverity::Moderate: return "MODERADO";
        case DriftSeverity::Severe:   return "SEVERO";
    }
    return "OK";
}

SDL_Color severityColor(DriftSeverity sev) noexcept {
    switch (sev) {
        case DriftSeverity::None:     return kColGreen;
        case DriftSeverity::Mild:     return kColYellow;
        case DriftSeverity::Moderate: return kColOrange;
        case DriftSeverity::Severe:   return kColRed;
    }
    return kColMuted;
}

const char* stabilityLabel(PollingStability st) noexcept {
    switch (st) {
        case PollingStability::Unknown:  return "COLETANDO...";
        case PollingStability::Stable:   return "ESTAVEL";
        case PollingStability::Moderate: return "MODERADO";
        case PollingStability::Unstable: return "INSTAVEL";
    }
    return "COLETANDO...";
}

SDL_Color stabilityColor(PollingStability st) noexcept {
    switch (st) {
        case PollingStability::Unknown:  return kColMuted;
        case PollingStability::Stable:   return kColGreen;
        case PollingStability::Moderate: return kColYellow;
        case PollingStability::Unstable: return kColRed;
    }
    return kColMuted;
}

const char* actuatorKindLabel(ActuatorKind k) noexcept {
    switch (k) {
        case ActuatorKind::None:           return "Ausente";
        case ActuatorKind::LinearResonant: return "HD Rumble (LRA)";
        case ActuatorKind::GcErm:          return "GameCube (ERM)";
        case ActuatorKind::Unsupported:    return "Terceiro / Limitado";
    }
    return "Ausente";
}

const char* channelLabel(RumbleChannel ch) noexcept {
    switch (ch) {
        case RumbleChannel::Left:  return "ESQUERDO (L)";
        case RumbleChannel::Right: return "DIREITO (R)";
        case RumbleChannel::Both:  return "AMBOS (L+R)";
    }
    return "AMBOS";
}

const char* patternLabel(RumblePattern p) noexcept {
    switch (p) {
        case RumblePattern::Stopped:    return "PARADO";
        case RumblePattern::ShortPulse: return "PULSO CURTO";
        case RumblePattern::DoubleTap:  return "PULSO DUPLO";
        case RumblePattern::FreqSweep:  return "VARREDURA FREQ";
        case RumblePattern::Continuous: return "CONTINUO (CAP 8s)";
    }
    return "PARADO";
}

} // namespace

UiRenderer::~UiRenderer() {
    shutdown();
}

bool UiRenderer::init() noexcept {
    for (std::size_t i = 0; i < kCircularitySectors; ++i) {
        const float ang = (static_cast<float>(i) / static_cast<float>(kCircularitySectors)) * kTwoPi;
        cos_lut_[i] = std::cos(ang);
        sin_lut_[i] = std::sin(ang);
    }

    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        return false;
    }

    window_ = SDL_CreateWindow(
        "InputTest-Pro",
        SDL_WINDOWPOS_CENTERED,
        SDL_WINDOWPOS_CENTERED,
        kLogicalWidth,
        kLogicalHeight,
        SDL_WINDOW_SHOWN);
    if (!window_) {
        shutdown();
        return false;
    }

    renderer_ = SDL_CreateRenderer(
        window_, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!renderer_) {
        renderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_SOFTWARE);
    }
    if (!renderer_) {
        shutdown();
        return false;
    }

    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    SDL_RenderSetLogicalSize(renderer_, kLogicalWidth, kLogicalHeight);

    if (TTF_Init() == 0) {
        ttf_inited_ = true;
    }

#ifdef __SWITCH__
    if (ttf_inited_ && R_SUCCEEDED(plInitialize(PlServiceType_User))) {
        pl_inited_ = true;
        PlFontData font_data{};
        if (R_SUCCEEDED(plGetSharedFontByType(&font_data, PlSharedFontType_Standard))) {
            auto loadSize = [&](int pt, GlyphAtlas& atlas) {
                SDL_RWops* rw = SDL_RWFromConstMem(font_data.address, static_cast<int>(font_data.size));
                if (!rw) return;
                TTF_Font* f = TTF_OpenFontRW(rw, 1, pt);
                if (f) {
                    buildAtlasFromFont(f, atlas);
                    TTF_CloseFont(f);
                }
            };
            loadSize(21, font_large_);
            loadSize(15, font_med_);
            loadSize(13, font_small_);
        }
    }
#endif

    return true;
}

void UiRenderer::shutdown() noexcept {
    destroyAtlas(font_large_);
    destroyAtlas(font_med_);
    destroyAtlas(font_small_);

#ifdef __SWITCH__
    if (pl_inited_) {
        plExit();
        pl_inited_ = false;
    }
#endif
    if (ttf_inited_) {
        TTF_Quit();
        ttf_inited_ = false;
    }
    if (renderer_) {
        SDL_DestroyRenderer(renderer_);
        renderer_ = nullptr;
    }
    if (window_) {
        SDL_DestroyWindow(window_);
        window_ = nullptr;
    }
    SDL_Quit();
}

bool UiRenderer::buildAtlasFromFont(TTF_Font* font, GlyphAtlas& out) noexcept {
    if (!font || !renderer_) return false;

    const int line_h = TTF_FontLineSkip(font);
    const int cell_w = line_h + 6;
    const int cell_h = line_h + 4;
    const int cols = 16;
    const int rows = 6; // 96 printable ASCII chars (32..127)
    const int atlas_w = cols * cell_w;
    const int atlas_h = rows * cell_h;

    SDL_Surface* atlas_surf = SDL_CreateRGBSurfaceWithFormat(
        0, atlas_w, atlas_h, 32, SDL_PIXELFORMAT_RGBA32);
    if (!atlas_surf) return false;

    SDL_FillRect(atlas_surf, nullptr, 0);
    SDL_Color white = {255, 255, 255, 255};

    for (int i = 0; i < 95; ++i) {
        char str[2] = {static_cast<char>(32 + i), '\0'};
        SDL_Surface* glyph = TTF_RenderText_Blended(font, str, white);
        if (!glyph) {
            out.rects[i] = {0, 0, 0, 0};
            out.advances[i] = cell_w / 2;
            continue;
        }

        const int gx = (i % cols) * cell_w;
        const int gy = (i / cols) * cell_h;
        SDL_Rect dst = {gx, gy, glyph->w, glyph->h};
        SDL_SetSurfaceBlendMode(glyph, SDL_BLENDMODE_NONE);
        SDL_BlitSurface(glyph, nullptr, atlas_surf, &dst);

        out.rects[i] = {gx, gy, glyph->w, glyph->h};
        int minx = 0, maxx = 0, miny = 0, maxy = 0, adv = glyph->w;
        if (TTF_GlyphMetrics(font, static_cast<Uint16>(32 + i), &minx, &maxx, &miny, &maxy, &adv) == 0) {
            out.advances[i] = adv;
        } else {
            out.advances[i] = glyph->w;
        }
        SDL_FreeSurface(glyph);
    }

    out.texture = SDL_CreateTextureFromSurface(renderer_, atlas_surf);
    SDL_FreeSurface(atlas_surf);
    if (!out.texture) return false;

    SDL_SetTextureBlendMode(out.texture, SDL_BLENDMODE_BLEND);
    out.line_height = line_h;
    out.valid = true;
    return true;
}

void UiRenderer::destroyAtlas(GlyphAtlas& atlas) noexcept {
    if (atlas.texture) {
        SDL_DestroyTexture(atlas.texture);
        atlas.texture = nullptr;
    }
    atlas.valid = false;
}

void UiRenderer::drawText(
    const GlyphAtlas& atlas, int x, int y, const char* text, SDL_Color color) noexcept {
    if (!text || !renderer_ || !atlas.valid) return;

    SDL_SetTextureColorMod(atlas.texture, color.r, color.g, color.b);
    SDL_SetTextureAlphaMod(atlas.texture, color.a);

    int pen_x = x;
    for (const char* p = text; *p != '\0'; ++p) {
        unsigned char c = static_cast<unsigned char>(*p);
        if (c == '\n') {
            pen_x = x;
            y += atlas.line_height;
            continue;
        }
        if (c < 32 || c > 126) c = '?';
        const std::size_t idx = static_cast<std::size_t>(c - 32);
        const SDL_Rect& src = atlas.rects[idx];
        if (src.w > 0 && src.h > 0) {
            SDL_Rect dst = {pen_x, y, src.w, src.h};
            SDL_RenderCopy(renderer_, atlas.texture, &src, &dst);
        }
        pen_x += atlas.advances[idx];
    }
}

void UiRenderer::drawRectFilled(int x, int y, int w, int h, SDL_Color color) noexcept {
    SDL_SetRenderDrawColor(renderer_, color.r, color.g, color.b, color.a);
    SDL_Rect r = {x, y, w, h};
    SDL_RenderFillRect(renderer_, &r);
}

void UiRenderer::drawRectOutline(int x, int y, int w, int h, SDL_Color color) noexcept {
    SDL_SetRenderDrawColor(renderer_, color.r, color.g, color.b, color.a);
    SDL_Rect r = {x, y, w, h};
    SDL_RenderDrawRect(renderer_, &r);
}

void UiRenderer::drawCircleOutline(int cx, int cy, int radius, SDL_Color color) noexcept {
    if (radius <= 0) return;
    SDL_SetRenderDrawColor(renderer_, color.r, color.g, color.b, color.a);
    for (std::size_t i = 0; i < kCircularitySectors; ++i) {
        const std::size_t next = (i + 1) % kCircularitySectors;
        const int x1 = cx + static_cast<int>(std::lround(cos_lut_[i] * static_cast<float>(radius)));
        const int y1 = cy - static_cast<int>(std::lround(sin_lut_[i] * static_cast<float>(radius)));
        const int x2 = cx + static_cast<int>(std::lround(cos_lut_[next] * static_cast<float>(radius)));
        const int y2 = cy - static_cast<int>(std::lround(sin_lut_[next] * static_cast<float>(radius)));
        SDL_RenderDrawLine(renderer_, x1, y1, x2, y2);
    }
}

void UiRenderer::drawDisk(int cx, int cy, int radius, SDL_Color color) noexcept {
    SDL_SetRenderDrawColor(renderer_, color.r, color.g, color.b, color.a);
    for (int dy = -radius; dy <= radius; ++dy) {
        const int dx = static_cast<int>(std::sqrt(static_cast<float>(radius * radius - dy * dy)));
        SDL_RenderDrawLine(renderer_, cx - dx, cy + dy, cx + dx, cy + dy);
    }
}

void UiRenderer::drawProgressBar(
    int x, int y, int w, int h, float ratio, SDL_Color bg, SDL_Color fg) noexcept {
    drawRectFilled(x, y, w, h, bg);
    const float clamped = clampFloat(ratio, 0.0f, 1.0f);
    const int fill_w = static_cast<int>(std::lround(static_cast<float>(w) * clamped));
    if (fill_w > 0) {
        drawRectFilled(x, y, fill_w, h, fg);
    }
    drawRectOutline(x, y, w, h, kColBorder);
}

// =============================================================================
// Header & Footer
// =============================================================================
void UiRenderer::drawHeader(const UiState& ui) noexcept {
    drawRectFilled(0, 0, kLogicalWidth, 64, kColPanel);
    drawRectFilled(0, 63, kLogicalWidth, 1, kColBorder);

    drawText(font_large_, 22, 10, "InputTest-Pro", kColAccent);
    drawText(font_small_, 22, 38, "Calibrador de Deadzone, Drift, Snapback & HID Polling", kColMuted);

    // Tabs
    const char* tab_names[4] = {
        "1. POLAR & DRIFT",
        "2. POLLING HID",
        "3. HD RUMBLE",
        "4. EXPORTAR"
    };

    int tx = 415;
    for (int i = 0; i < 4; ++i) {
        const bool active = (static_cast<int>(ui.active_tab) == i);
        const int tw = 152;
        drawRectFilled(tx, 14, tw, 36, active ? kColAccentDim : kColPanelAlt);
        drawRectOutline(tx, 14, tw, 36, active ? kColAccent : kColBorder);
        drawText(font_small_, tx + 10, 24, tab_names[i], active ? kColText : kColMuted);
        tx += tw + 8;
    }

    // Active controller badge (right side)
    char ctrl_line[96];
    std::snprintf(ctrl_line, sizeof(ctrl_line), "%s | %s",
                  ui.identity.display_name, ui.is_docked ? "DOCKED" : "HANDHELD");
    drawText(font_small_, 1062, 16, ctrl_line, ui.controller_connected ? kColGreen : kColRed);

    char slot_line[48];
    if (ui.player_slot_mode == 0) {
        std::snprintf(slot_line, sizeof(slot_line), "Slot: AUTO (HH/P1)");
    } else {
        std::snprintf(slot_line, sizeof(slot_line), "Slot: PLAYER %d", ui.player_slot_mode);
    }
    drawText(font_small_, 1062, 36, slot_line, kColMuted);
}

void UiRenderer::drawFooter(const UiState& ui, const RumbleController& rumble) noexcept {
    drawRectFilled(0, 676, kLogicalWidth, 44, kColPanel);
    drawRectFilled(0, 676, kLogicalWidth, 1, kColBorder);

    const char* hints = "";
    switch (ui.active_tab) {
        case UiTab::Polar:
            hints = "[L/R] Abas  [Up/Down] Deadzone  [X] Teste Drift  [ZL] 3-5s  [ZR] Heatmap  [Y] Reset  [-] Stop  [+] Sair";
            break;
        case UiTab::Polling:
            hints = "[L/R] Abas  [Mova os analogicos] Medir HID Hz ativo  [Y] Limpar Amostras  [-] Stop Rumble  [+] Sair";
            break;
        case UiTab::Rumble:
            hints = "[L/R] Abas  [Up/Down] Parametro  [Left/Right] Ajustar  [A] Pulso  [X] Duplo  [Y] Sweep  [ZR] Continuo  [-/+] STOP ALL";
            break;
        case UiTab::Export:
            hints = "[L/R] Abas  [A] Exportar JSON + Remap INI  [X] Backup & Reset  [Y] Trocar Player Slot  [-] Stop Rumble  [+] Sair";
            break;
        default:
            break;
    }

    drawText(font_small_, 20, 690, hints, kColMuted);

    if (rumble.isVibrating()) {
        drawRectFilled(1080, 682, 182, 30, kColRed);
        drawText(font_small_, 1094, 689, "RUMBLE ATIVO (- STOP)", kColBg);
    }
}

// =============================================================================
// Tab 1: Polar, Drift, Snapback & Circularity
// =============================================================================
void UiRenderer::drawPolarGraph(
    int cx,
    int cy,
    int radius,
    const char* label,
    const StickTelemetry& stick,
    float deadzone,
    bool show_heatmap) noexcept {
    const int box_half = radius + 24;
    drawRectFilled(cx - box_half, cy - box_half - 10, box_half * 2, box_half * 2 + 16, kColPanel);
    drawRectOutline(cx - box_half, cy - box_half - 10, box_half * 2, box_half * 2 + 16, kColBorder);

    drawText(font_med_, cx - box_half + 12, cy - box_half - 2, label, kColText);

    // Optional noise heatmap around center (mapped to inner 30% range magnified onto circle)
    if (show_heatmap && stick.heatmap().maxHits() > 0) {
        const float max_h = static_cast<float>(stick.heatmap().maxHits());
        const int map_radius = static_cast<int>(std::lround(static_cast<float>(radius) * NoiseHeatmap::kCenterRange));
        const int cell_px = std::max(2, (map_radius * 2) / static_cast<int>(kHeatmapGridSize));
        const int origin_x = cx - (cell_px * static_cast<int>(kHeatmapGridSize)) / 2;
        const int origin_y = cy - (cell_px * static_cast<int>(kHeatmapGridSize)) / 2;

        for (std::size_t gy = 0; gy < kHeatmapGridSize; ++gy) {
            for (std::size_t gx = 0; gx < kHeatmapGridSize; ++gx) {
                const uint16_t hits = stick.heatmap().cell(gx, gy);
                if (hits == 0) continue;
                const float norm = std::sqrt(static_cast<float>(hits) / max_h);
                SDL_Color hc = {
                    static_cast<Uint8>(255),
                    static_cast<Uint8>(220 - static_cast<int>(norm * 160.0f)),
                    static_cast<Uint8>(50),
                    static_cast<Uint8>(45 + static_cast<int>(norm * 145.0f))
                };
                drawRectFilled(
                    origin_x + static_cast<int>(gx) * cell_px,
                    origin_y + static_cast<int>(gy) * cell_px,
                    cell_px, cell_px, hc);
            }
        }
    }

    // Concentric polar grid
    drawCircleOutline(cx, cy, radius / 4, kColGrid);
    drawCircleOutline(cx, cy, radius / 2, kColGrid);
    drawCircleOutline(cx, cy, (radius * 3) / 4, kColGrid);
    drawCircleOutline(cx, cy, radius, kColMuted);

    // Crosshairs
    SDL_SetRenderDrawColor(renderer_, kColGrid.r, kColGrid.g, kColGrid.b, 255);
    SDL_RenderDrawLine(renderer_, cx - radius, cy, cx + radius, cy);
    SDL_RenderDrawLine(renderer_, cx, cy - radius, cx, cy + radius);

    // Deadzone ring
    const int dz_r = static_cast<int>(std::lround(deadzone * static_cast<float>(radius)));
    drawCircleOutline(cx, cy, dz_r, kColDeadzone);

    // Circularity envelope polygon
    const auto& sectors = stick.circularity().sectorMaxRadii();
    for (std::size_t i = 0; i < kCircularitySectors; ++i) {
        const float r1 = sectors[i];
        const float r2 = sectors[(i + 1) % kCircularitySectors];
        if (r1 <= 0.0f) continue;

        const float err = std::fabs(r1 - 1.0f);
        SDL_Color seg_col = (err <= 0.06f) ? kColGreen : ((err <= 0.12f) ? kColYellow : kColOrange);
        SDL_SetRenderDrawColor(renderer_, seg_col.r, seg_col.g, seg_col.b, 220);

        const int x1 = cx + static_cast<int>(std::lround(cos_lut_[i] * r1 * static_cast<float>(radius)));
        const int y1 = cy - static_cast<int>(std::lround(sin_lut_[i] * r1 * static_cast<float>(radius)));
        if (r2 > 0.0f) {
            const std::size_t next = (i + 1) % kCircularitySectors;
            const int x2 = cx + static_cast<int>(std::lround(cos_lut_[next] * r2 * static_cast<float>(radius)));
            const int y2 = cy - static_cast<int>(std::lround(sin_lut_[next] * r2 * static_cast<float>(radius)));
            SDL_RenderDrawLine(renderer_, x1, y1, x2, y2);
        } else {
            drawDisk(x1, y1, 2, seg_col);
        }
    }

    // Recent trail (ring buffer oldest -> newest)
    const auto& trail = stick.trail();
    const std::size_t n = trail.size();
    if (n > 1) {
        for (std::size_t i = 1; i < n; ++i) {
            const StickSample& a = trail.at_oldest(i - 1);
            const StickSample& b = trail.at_oldest(i);
            const Uint8 alpha = static_cast<Uint8>(30 + (i * 210) / n);
            SDL_SetRenderDrawColor(renderer_, kColAccent.r, kColAccent.g, kColAccent.b, alpha);
            const int ax = cx + static_cast<int>(std::lround(a.x * static_cast<float>(radius)));
            const int ay = cy - static_cast<int>(std::lround(a.y * static_cast<float>(radius)));
            const int bx = cx + static_cast<int>(std::lround(b.x * static_cast<float>(radius)));
            const int by = cy - static_cast<int>(std::lround(b.y * static_cast<float>(radius)));
            SDL_RenderDrawLine(renderer_, ax, ay, bx, by);
        }
    }

    // Last snapback overshoot marker
    if (stick.snapback().hasLastEvent()) {
        const SnapbackEvent ev = stick.snapback().lastEvent();
        const int sx = cx + static_cast<int>(std::lround(ev.overshoot_x * static_cast<float>(radius)));
        const int sy = cy - static_cast<int>(std::lround(ev.overshoot_y * static_cast<float>(radius)));
        SDL_SetRenderDrawColor(renderer_, kColRed.r, kColRed.g, kColRed.b, 200);
        SDL_RenderDrawLine(renderer_, cx, cy, sx, sy);
        drawDisk(sx, sy, 4, kColRed);
    }

    // Instantaneous vector & dot
    const StickSample& cur = stick.current();
    const int px = cx + static_cast<int>(std::lround(cur.x * static_cast<float>(radius)));
    const int py = cy - static_cast<int>(std::lround(cur.y * static_cast<float>(radius)));
    const bool outside = (cur.magnitude > deadzone);
    SDL_Color vec_col = outside ? kColAccent : kColGreen;
    SDL_SetRenderDrawColor(renderer_, vec_col.r, vec_col.g, vec_col.b, 255);
    SDL_RenderDrawLine(renderer_, cx, cy, px, py);
    drawDisk(px, py, 5, vec_col);
}

void UiRenderer::drawStickCard(
    int x, int y, int w, int h, const char* title, const StickTelemetry& stick, float deadzone) noexcept {
    drawRectFilled(x, y, w, h, kColPanel);
    drawRectOutline(x, y, w, h, kColBorder);

    const StickSample& cur = stick.current();
    const DriftReport drift = stick.drift().report();
    const CircularityReport circ = stick.circularity().report();
    const SnapbackDetector& snap = stick.snapback();

    char line[128];
    std::snprintf(line, sizeof(line), "%s  |  Raw: (%6d, %6d)  Norm: (%+.3f, %+.3f)  Mag: %.3f",
                  title, cur.raw_x, cur.raw_y, cur.x, cur.y, cur.magnitude);
    drawText(font_small_, x + 12, y + 10, line, kColText);

    // Drift row
    if (drift.state == DriftState::Sampling) {
        const float ratio = static_cast<float>(drift.elapsed_ms) / static_cast<float>(drift.target_ms);
        std::snprintf(line, sizeof(line), "DRIFT: Amostrando repouso (NAO TOQUE)... %u/%u ms",
                      drift.elapsed_ms, drift.target_ms);
        drawText(font_small_, x + 12, y + 34, line, kColYellow);
        drawProgressBar(x + 12, y + 54, w - 24, 12, ratio, kColPanelAlt, kColYellow);
    } else if (drift.state == DriftState::Completed) {
        std::snprintf(line, sizeof(line),
                      "DRIFT [%s]: Off=(%+.3f,%+.3f)  Mean=%.3f  Peak=%.3f  RMS=%.4f  >DZ=%.1f%%",
                      severityLabel(drift.severity),
                      drift.offset_x, drift.offset_y,
                      drift.mean_magnitude, drift.peak_magnitude,
                      drift.jitter_rms, drift.pct_outside_deadzone);
        drawText(font_small_, x + 12, y + 38, line, severityColor(drift.severity));
    } else {
        std::snprintf(line, sizeof(line),
                      "DRIFT: Pressione [X] e solte os analogicos (amostragem de repouso).");
        drawText(font_small_, x + 12, y + 38, line, kColMuted);
    }

    // Snapback row
    if (snap.hasLastEvent()) {
        const SnapbackEvent ev = snap.lastEvent();
        std::snprintf(line, sizeof(line),
                      "SNAPBACK: %u ev | Ultimo: -%.1f%% (%.1f ms, %.0f deg) | Pior: -%.1f%%",
                      snap.totalEvents(),
                      ev.overshoot_magnitude * 100.0f,
                      ev.return_time_ms,
                      ev.axis_angle_deg,
                      snap.worstOvershoot() * 100.0f);
        SDL_Color scol = (snap.worstOvershoot() > deadzone) ? kColRed : kColOrange;
        drawText(font_small_, x + 12, y + 76, line, scol);
    } else {
        drawText(font_small_, x + 12, y + 76,
                 "SNAPBACK: 0 eventos (empurre a 100% e solte rapido para testar).", kColMuted);
    }

    // Circularity row
    std::snprintf(line, sizeof(line),
                  "CIRCULARIDADE: Cob=%.0f%% (%u/72) | Erro Med=%.2f%% | Max=%.2f%% | Raio Med=%.3f",
                  circ.coverage_pct, circ.sectors_covered,
                  circ.avg_error_pct, circ.max_error_pct, circ.mean_radius);
    SDL_Color ccol = (circ.sectors_covered < 36)
                         ? kColMuted
                         : ((circ.avg_error_pct <= 8.0f) ? kColGreen : kColYellow);
    drawText(font_small_, x + 12, y + 102, line, ccol);
}

void UiRenderer::drawPolarTab(const TelemetrySession& session, const UiState& ui) noexcept {
    // Top bar inside tab showing active deadzone and controls
    char info[160];
    std::snprintf(info, sizeof(info),
                  "Deadzone Ativa: %.2f (%.0f%%)  |  Heatmap Ruido: %s  |  Duracao Teste Drift: %u s  |  Gire 360 graus para Circularidade",
                  session.deadzone, session.deadzone * 100.0f,
                  ui.show_heatmap ? "ON" : "OFF",
                  ui.drift_duration_ms / 1000U);
    drawRectFilled(20, 74, 1240, 30, kColPanelAlt);
    drawRectOutline(20, 74, 1240, 30, kColBorder);
    drawText(font_small_, 32, 81, info, kColAccent);

    // Two large polar graphs
    drawPolarGraph(325, 316, 170, "STICK ESQUERDO (L)", session.left_stick, session.deadzone, ui.show_heatmap);
    drawPolarGraph(955, 316, 170, "STICK DIREITO (R)", session.right_stick, session.deadzone, ui.show_heatmap);

    // Legend column between polar graphs
    drawRectFilled(536, 128, 208, 376, kColPanel);
    drawRectOutline(536, 128, 208, 376, kColBorder);
    drawText(font_med_, 550, 140, "LEGENDA POLAR", kColText);
    drawText(font_small_, 550, 174, "- Circulo cinza: 1.00", kColMuted);
    drawText(font_small_, 550, 198, "- Anel amarelo: Deadzone", kColDeadzone);
    drawText(font_small_, 550, 222, "- Rastro ciano: 180 samp", kColAccent);
    drawText(font_small_, 550, 246, "- Borda verde: Circ <6%", kColGreen);
    drawText(font_small_, 550, 270, "- Borda laranja: >12%", kColOrange);
    drawText(font_small_, 550, 294, "- Ponto vermelho: Snap", kColRed);
    drawText(font_small_, 550, 318, "- Centro quente: Ruido", kColYellow);

    drawText(font_small_, 550, 362, "Protocolo Rapido:", kColAccent);
    drawText(font_small_, 550, 384, "1. [X] solto 4s (Drift)", kColMuted);
    drawText(font_small_, 550, 404, "2. Flick 100% (Snap)", kColMuted);
    drawText(font_small_, 550, 424, "3. Giro 360 (Circ.)", kColMuted);
    drawText(font_small_, 550, 444, "4. Aba 4 -> Exportar", kColMuted);

    // Bottom telemetry cards
    drawStickCard(20, 520, 610, 140, "STICK L", session.left_stick, session.deadzone);
    drawStickCard(650, 520, 610, 140, "STICK R", session.right_stick, session.deadzone);
}

// =============================================================================
// Tab 2: Polling & Jitter (HID)
// =============================================================================
void UiRenderer::drawPollingTab(const TelemetrySession& session) noexcept {
    const PollingStats hid = session.polling.computeHidStats();
    const PollingStats loop = session.polling.computeLoopStats();

    // Explicit transparency banner about Horizon OS HID abstraction
    drawRectFilled(20, 76, 1240, 54, kColPanelAlt);
    drawRectOutline(20, 76, 1240, 54, kColYellow);
    drawText(font_small_, 34, 84,
             "NOTA TECNICA (HID vs HARDWARE): O Horizon OS abstrai o radio Bluetooth/USB. O Hz e delta_us abaixo medem a taxa efetiva",
             kColYellow);
    drawText(font_small_, 34, 104,
             "observada na fila libnx (hid/pad), NAO a latencia eletrica de radio/osciloscopio. Mova um analogico continuamente para amostrar.",
             kColText);

    // Left panel: HID State-Change Delta stats
    drawRectFilled(20, 144, 420, 250, kColPanel);
    drawRectOutline(20, 144, 420, 250, kColBorder);
    drawText(font_med_, 34, 156, "TAXA EFETIVA HID (MUDANCAS)", kColAccent);

    char buf[128];
    std::snprintf(buf, sizeof(buf), "%.1f Hz", hid.effective_hz);
    drawText(font_large_, 34, 188, buf, kColText);

    std::snprintf(buf, sizeof(buf), "Estabilidade: %s", stabilityLabel(hid.stability));
    drawText(font_med_, 210, 192, buf, stabilityColor(hid.stability));

    std::snprintf(buf, sizeof(buf), "Amostras (buffer): %u / %u  (Total: %llu)",
                  hid.sample_count, static_cast<unsigned>(kPollingBufferCapacity),
                  static_cast<unsigned long long>(session.polling.totalStateChanges()));
    drawText(font_small_, 34, 232, buf, kColMuted);

    std::snprintf(buf, sizeof(buf), "Media:   %7.1f us  (%.2f ms)", hid.mean_us, hid.mean_us / 1000.0f);
    drawText(font_small_, 34, 258, buf, kColText);
    std::snprintf(buf, sizeof(buf), "Mediana: %7.1f us  |  Jitter Std: %.1f us", hid.median_us, hid.jitter_std_us);
    drawText(font_small_, 34, 282, buf, kColText);
    std::snprintf(buf, sizeof(buf), "P95:     %7.1f us  |  P99: %7.1f us", hid.p95_us, hid.p99_us);
    drawText(font_small_, 34, 306, buf, kColYellow);
    std::snprintf(buf, sizeof(buf), "Min:     %7u us  |  Max: %7u us", hid.min_us, hid.max_us);
    drawText(font_small_, 34, 330, buf, kColMuted);

    // Bottom-left panel: App loop cadence (separated from HID state changes)
    drawRectFilled(20, 408, 420, 248, kColPanel);
    drawRectOutline(20, 408, 420, 248, kColBorder);
    drawText(font_med_, 34, 420, "CADENCIA DO LOOP (padUpdate / VSync)", kColGreen);
    std::snprintf(buf, sizeof(buf), "Loop Hz: %.1f Hz  (Media: %.1f us)", loop.effective_hz, loop.mean_us);
    drawText(font_small_, 34, 456, buf, kColText);
    std::snprintf(buf, sizeof(buf), "Loop P95: %.1f us  |  P99: %.1f us", loop.p95_us, loop.p99_us);
    drawText(font_small_, 34, 482, buf, kColMuted);
    std::snprintf(buf, sizeof(buf), "Min: %u us  |  Max: %u us  |  Std: %.1f us",
                  loop.min_us, loop.max_us, loop.jitter_std_us);
    drawText(font_small_, 34, 508, buf, kColMuted);

    drawText(font_small_, 34, 548, "Interpretacao:", kColAccent);
    drawText(font_small_, 34, 570, "- Loop travado em ~60Hz (VSync) limita", kColMuted);
    drawText(font_small_, 34, 590, "  resolucao do delta a ~16.6ms por frame.", kColMuted);
    drawText(font_small_, 34, 610, "- Picos de P99 > 25ms indicam jitter BT", kColMuted);
    drawText(font_small_, 34, 630, "  ou interferencia 2.4GHz / adaptador.", kColMuted);

    // Right-top panel: Delta timeline graph
    const int gx = 456, gy = 144, gw = 804, gh = 280;
    drawRectFilled(gx, gy, gw, gh, kColPanel);
    drawRectOutline(gx, gy, gw, gh, kColBorder);
    drawText(font_med_, gx + 14, gy + 12, "HISTORICO DE DELTA HID (us) - Escala 0 a 35.000 us", kColText);

    const int plot_x = gx + 54;
    const int plot_y = gy + 44;
    const int plot_w = gw - 74;
    const int plot_h = gh - 64;
    drawRectFilled(plot_x, plot_y, plot_w, plot_h, kColBg);
    drawRectOutline(plot_x, plot_y, plot_w, plot_h, kColGrid);

    constexpr float kMaxScaleUs = 35000.0f;
    auto yForUs = [&](float us) -> int {
        const float norm = clampFloat(us / kMaxScaleUs, 0.0f, 1.0f);
        return plot_y + plot_h - static_cast<int>(std::lround(norm * static_cast<float>(plot_h)));
    };

    // Reference lines: 8.33ms (120Hz) and 16.67ms (60Hz)
    const int y_16ms = yForUs(16667.0f);
    const int y_8ms = yForUs(8333.0f);
    SDL_SetRenderDrawColor(renderer_, kColGreen.r, kColGreen.g, kColGreen.b, 90);
    SDL_RenderDrawLine(renderer_, plot_x, y_16ms, plot_x + plot_w, y_16ms);
    SDL_RenderDrawLine(renderer_, plot_x, y_8ms, plot_x + plot_w, y_8ms);
    drawText(font_small_, gx + 6, y_16ms - 7, "16.7ms", kColGreen);
    drawText(font_small_, gx + 10, y_8ms - 7, "8.3ms", kColGreen);

    // P99 line
    if (hid.sample_count > 0) {
        const int y_p99 = yForUs(hid.p99_us);
        SDL_SetRenderDrawColor(renderer_, kColRed.r, kColRed.g, kColRed.b, 140);
        SDL_RenderDrawLine(renderer_, plot_x, y_p99, plot_x + plot_w, y_p99);
    }

    // Plot samples
    const auto& deltas = session.polling.hidDeltas();
    const std::size_t count = deltas.size();
    if (count > 1) {
        const std::size_t max_vis = 256;
        const std::size_t start = (count > max_vis) ? (count - max_vis) : 0;
        const std::size_t vis_n = count - start;
        SDL_SetRenderDrawColor(renderer_, kColAccent.r, kColAccent.g, kColAccent.b, 255);
        for (std::size_t i = 1; i < vis_n; ++i) {
            const int x1 = plot_x + static_cast<int>(((i - 1) * static_cast<std::size_t>(plot_w)) / (vis_n - 1));
            const int x2 = plot_x + static_cast<int>((i * static_cast<std::size_t>(plot_w)) / (vis_n - 1));
            const int y1 = yForUs(static_cast<float>(deltas.at_oldest(start + i - 1)));
            const int y2 = yForUs(static_cast<float>(deltas.at_oldest(start + i)));
            SDL_RenderDrawLine(renderer_, x1, y1, x2, y2);
        }
    }

    // Right-bottom panel: Latency Histogram (12 buckets, 3ms each -> 0..36+ms)
    const int hx = 456, hy = 438, hw = 804, hh = 218;
    drawRectFilled(hx, hy, hw, hh, kColPanel);
    drawRectOutline(hx, hy, hw, hh, kColBorder);
    drawText(font_med_, hx + 14, hy + 12, "DISTRIBUICAO DE LATENCIA HID (Buckets de 3 ms)", kColText);

    constexpr int kBuckets = 12;
    std::array<uint32_t, kBuckets> hist{};
    uint32_t max_bin = 1;
    for (std::size_t i = 0; i < count; ++i) {
        int b = static_cast<int>(deltas.at_oldest(i) / 3000U);
        if (b >= kBuckets) b = kBuckets - 1;
        ++hist[static_cast<std::size_t>(b)];
        if (hist[static_cast<std::size_t>(b)] > max_bin) {
            max_bin = hist[static_cast<std::size_t>(b)];
        }
    }

    const int bar_area_x = hx + 24;
    const int bar_area_y = hy + 46;
    const int bar_area_h = hh - 78;
    const int slot_w = (hw - 48) / kBuckets;

    for (int b = 0; b < kBuckets; ++b) {
        const float ratio = static_cast<float>(hist[static_cast<std::size_t>(b)]) / static_cast<float>(max_bin);
        const int bh = static_cast<int>(std::lround(ratio * static_cast<float>(bar_area_h)));
        const int bx = bar_area_x + b * slot_w + 6;
        const int bw = slot_w - 12;
        SDL_Color bcol = (b <= 5) ? kColAccent : ((b <= 7) ? kColYellow : kColRed);
        if (bh > 0) {
            drawRectFilled(bx, bar_area_y + (bar_area_h - bh), bw, bh, bcol);
        }
        drawRectOutline(bx, bar_area_y, bw, bar_area_h, kColGrid);

        char blab[16];
        if (b == kBuckets - 1) {
            std::snprintf(blab, sizeof(blab), "%d+", b * 3);
        } else {
            std::snprintf(blab, sizeof(blab), "%d-%d", b * 3, (b + 1) * 3);
        }
        drawText(font_small_, bx, bar_area_y + bar_area_h + 6, blab, kColMuted);
    }
}

// =============================================================================
// Tab 3: HD Rumble / Linear
// =============================================================================
void UiRenderer::drawRumbleTab(const RumbleController& rumble, const UiState& ui) noexcept {
    // Safety banner
    drawRectFilled(20, 76, 1240, 44, kColPanelAlt);
    drawRectOutline(20, 76, 1240, 44, rumble.isVibrating() ? kColRed : kColAccent);
    char banner[220];
    std::snprintf(banner, sizeof(banner),
                  "STATUS: %s  |  Modo Ativo: %s  |  STOP ALL IMEDIATO: [-] ou [+] ou trocar de aba",
                  rumble.statusMessage(), patternLabel(rumble.activePattern()));
    drawText(font_small_, 34, 90, banner, rumble.isVibrating() ? kColRed : kColText);

    // Left column: Parameter sliders
    drawRectFilled(20, 134, 720, 522, kColPanel);
    drawRectOutline(20, 134, 720, 522, kColBorder);
    drawText(font_med_, 36, 148, "PARAMETROS HD RUMBLE (Faixas Seguras LRA)", kColAccent);

    const RumbleParams& p = rumble.params();

    struct RowDef {
        const char* name;
        float ratio;
        char val_str[48];
    };
    RowDef rows[5] = {
        { "amp_low   (0.00 - 1.00)",  p.amp_low, {} },
        { "freq_low  (45 - 320 Hz)",  (p.freq_low - kRumbleMinFreqLow) / (kRumbleMaxFreqLow - kRumbleMinFreqLow), {} },
        { "amp_high  (0.00 - 1.00)",  p.amp_high, {} },
        { "freq_high (85 - 640 Hz)",  (p.freq_high - kRumbleMinFreqHigh) / (kRumbleMaxFreqHigh - kRumbleMinFreqHigh), {} },
        { "canal     (L / R / L+R)",  static_cast<float>(p.channel) / 2.0f, {} }
    };
    std::snprintf(rows[0].val_str, sizeof(rows[0].val_str), "%.2f", p.amp_low);
    std::snprintf(rows[1].val_str, sizeof(rows[1].val_str), "%.0f Hz", p.freq_low);
    std::snprintf(rows[2].val_str, sizeof(rows[2].val_str), "%.2f", p.amp_high);
    std::snprintf(rows[3].val_str, sizeof(rows[3].val_str), "%.0f Hz", p.freq_high);
    std::snprintf(rows[4].val_str, sizeof(rows[4].val_str), "%s", channelLabel(p.channel));

    for (int i = 0; i < 5; ++i) {
        const int ry = 192 + i * 82;
        const bool sel = (ui.rumble_selected_row == i);
        drawRectFilled(36, ry, 688, 68, sel ? kColPanelAlt : kColBg);
        drawRectOutline(36, ry, 688, 68, sel ? kColAccent : kColBorder);

        drawText(font_med_, 52, ry + 10, rows[i].name, sel ? kColAccent : kColText);
        drawText(font_med_, 560, ry + 10, rows[i].val_str, sel ? kColYellow : kColText);
        drawProgressBar(52, ry + 40, 656, 14, rows[i].ratio, kColPanel, sel ? kColAccent : kColGreen);
    }

    // Right column: Actuators & Test Presets
    drawRectFilled(758, 134, 502, 224, kColPanel);
    drawRectOutline(758, 134, 502, 224, kColBorder);
    drawText(font_med_, 774, 148, "ATUADORES DETECTADOS", kColAccent);

    char line[128];
    std::snprintf(line, sizeof(line), "Permissao do Sistema: %s",
                  rumble.isSystemPermitted() ? "PERMITIDA" : "DESATIVADA NAS CONFIGS");
    drawText(font_small_, 774, 184, line, rumble.isSystemPermitted() ? kColGreen : kColRed);

    std::snprintf(line, sizeof(line), "Total de Handles: %d", rumble.actuatorCount());
    drawText(font_small_, 774, 210, line, kColText);

    for (int i = 0; i < 2; ++i) {
        const ActuatorStatus& st = rumble.actuatorStatus(i);
        std::snprintf(line, sizeof(line), "Atuador %d: %s  (init=%s, rc=0x%X)",
                      i + 1, actuatorKindLabel(st.kind),
                      st.initialized ? "SIM" : "NAO", st.last_result);
        SDL_Color col = (st.kind == ActuatorKind::LinearResonant || st.kind == ActuatorKind::GcErm)
                            ? kColGreen
                            : kColMuted;
        drawText(font_small_, 774, 240 + i * 28, line, col);
    }

    drawText(font_small_, 774, 306,
             "Controles terceiros / Mission Control sem HD Rumble", kColMuted);
    drawText(font_small_, 774, 326,
             "sao tratados com fallback seguro (sem crash).", kColMuted);

    // Presets box
    drawRectFilled(758, 374, 502, 282, kColPanel);
    drawRectOutline(758, 374, 502, 282, kColBorder);
    drawText(font_med_, 774, 388, "DISPARAR TESTES DE VIBRACAO", kColAccent);

    drawText(font_med_, 774, 428, "[A]  Pulso Curto (120 ms)", kColText);
    drawText(font_med_, 774, 464, "[X]  Pulso Duplo (80/90/80 ms)", kColText);
    drawText(font_med_, 774, 500, "[Y]  Varredura de Frequencia (2.4 s)", kColText);
    drawText(font_med_, 774, 536, "[ZR] Continuo (auto-corte 8.0 s)", kColYellow);

    drawRectFilled(774, 582, 470, 52, kColRed);
    drawText(font_med_, 826, 598, "[-] ou [+]  STOP ALL IMEDIATO", kColBg);
}

// =============================================================================
// Tab 4: Calibration & Export
// =============================================================================
void UiRenderer::drawExportTab(const TelemetrySession& session, const UiState& ui) noexcept {
    const CalibrationRecommendation rec = computeCalibrationRecommendation(session);

    auto drawCalCard = [&](int x, int y, int w, int h, const char* title, const StickCalibration& c) {
        drawRectFilled(x, y, w, h, kColPanel);
        drawRectOutline(x, y, w, h, kColBorder);
        drawText(font_med_, x + 16, y + 14, title, kColAccent);

        char buf[128];
        std::snprintf(buf, sizeof(buf), "Drift medido: %s   |   Circularidade (>=50%%): %s",
                      c.drift_measured ? "SIM" : "NAO (padrao)",
                      c.circularity_measured ? "SIM" : "NAO (1.00x)");
        drawText(font_small_, x + 16, y + 46, buf,
                 (c.drift_measured && c.circularity_measured) ? kColGreen : kColYellow);

        std::snprintf(buf, sizeof(buf), "Offset Centro Sugerido:  X = %+.4f (%+d)   Y = %+.4f (%+d)",
                      c.center_offset_x, c.center_offset_raw_x,
                      c.center_offset_y, c.center_offset_raw_y);
        drawText(font_small_, x + 16, y + 82, buf, kColText);

        std::snprintf(buf, sizeof(buf), "Deadzone Segura (COM offset):  %.3f  (%.1f%%  |  raw %d)",
                      c.inner_deadzone, c.inner_deadzone * 100.0f, c.inner_deadzone_raw);
        drawText(font_small_, x + 16, y + 112, buf, kColGreen);

        std::snprintf(buf, sizeof(buf), "Deadzone Segura (SEM offset):  %.3f  (%.1f%%  |  raw %d)",
                      c.uncompensated_deadzone, c.uncompensated_deadzone * 100.0f,
                      c.uncompensated_deadzone_raw);
        drawText(font_small_, x + 16, y + 142, buf, kColYellow);

        std::snprintf(buf, sizeof(buf), "Escala Externa (Outer Scale):  %.3fx", c.outer_scale);
        drawText(font_small_, x + 16, y + 172, buf, kColText);
    };

    drawCalCard(20, 78, 610, 214, "CALIBRACAO SUGERIDA - STICK ESQUERDO (L)", rec.left);
    drawCalCard(650, 78, 610, 214, "CALIBRACAO SUGERIDA - STICK DIREITO (R)", rec.right);

    // Export paths & controls
    drawRectFilled(20, 308, 1240, 204, kColPanel);
    drawRectOutline(20, 308, 1240, 204, kColBorder);
    drawText(font_med_, 36, 322, "EXPORTACAO ATOMICA EM SD (.tmp + rename) & BACKUP", kColAccent);

    char path_line[180];
    std::snprintf(path_line, sizeof(path_line),
                  "Perfil JSON:   %s/profiles/%s.json", kDefaultConfigBaseDir, ui.identity.slug);
    drawText(font_small_, 36, 358, path_line, kColText);

    std::snprintf(path_line, sizeof(path_line),
                  "Remap Rapido:  %s/profiles/%s_remap.ini", kDefaultConfigBaseDir, ui.identity.slug);
    drawText(font_small_, 36, 384, path_line, kColText);

    std::snprintf(path_line, sizeof(path_line),
                  "Overlay OVL:   %s/active_profile.ini   |   Backups: %s/backups/",
                  kDefaultConfigBaseDir, kDefaultConfigBaseDir);
    drawText(font_small_, 36, 410, path_line, kColMuted);

    drawText(font_med_, 36, 452, "[A] Exportar Perfil + Remap INI", kColGreen);
    drawText(font_med_, 430, 452, "[X] Backup & Reset Padrao", kColOrange);
    drawText(font_med_, 790, 452, "[Y] Trocar Player Slot", kColAccent);

    // Disclaimer about third-party plugin schemas
    drawRectFilled(20, 526, 1240, 62, kColPanelAlt);
    drawRectOutline(20, 526, 1240, 62, kColYellow);
    drawText(font_small_, 34, 536,
             "AVISO DE COMPATIBILIDADE: O arquivo *_remap.ini exporta valores estruturados com comentarios para sys-con / Mission Control.",
             kColYellow);
    drawText(font_small_, 34, 558,
             "Sempre confira o schema exato da versao do seu plugin de remapeamento antes de aplicar diretamente na pasta do plugin.",
             kColText);

    // Last operation result banner
    drawRectFilled(20, 602, 1240, 54, kColPanel);
    drawRectOutline(20, 602, 1240, 54,
                    ui.has_export_status ? (ui.last_export.ok ? kColGreen : kColRed) : kColBorder);
    if (ui.has_export_status) {
        drawText(font_med_, 34, 619, ui.last_export.message,
                 ui.last_export.ok ? kColGreen : kColRed);
    } else {
        drawText(font_small_, 34, 621,
                 "Nenhuma exportacao realizada nesta sessao. Execute Drift + Circularidade e pressione [A].",
                 kColMuted);
    }
}

// =============================================================================
// Main Render Pass
// =============================================================================
void UiRenderer::render(
    const TelemetrySession& session,
    const RumbleController& rumble,
    const UiState& ui) noexcept {
    if (!renderer_) return;

    SDL_SetRenderDrawColor(renderer_, kColBg.r, kColBg.g, kColBg.b, 255);
    SDL_RenderClear(renderer_);

    drawHeader(ui);

    switch (ui.active_tab) {
        case UiTab::Polar:
            drawPolarTab(session, ui);
            break;
        case UiTab::Polling:
            drawPollingTab(session);
            break;
        case UiTab::Rumble:
            drawRumbleTab(rumble, ui);
            break;
        case UiTab::Export:
            drawExportTab(session, ui);
            break;
        default:
            break;
    }

    drawFooter(ui, rumble);
    SDL_RenderPresent(renderer_);
}

} // namespace inputtest
