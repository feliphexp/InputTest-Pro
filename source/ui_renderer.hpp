#pragma once

#include "profile_exporter.hpp"
#include "rumble_test.hpp"
#include "telemetry.hpp"

#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>

#include <array>
#include <cstdint>

namespace inputtest {

enum class UiTab : uint8_t {
    Polar = 0,
    Polling = 1,
    Rumble = 2,
    Export = 3,
    Count = 4
};

struct UiState {
    UiTab active_tab = UiTab::Polar;
    bool show_heatmap = true;
    uint32_t drift_duration_ms = 4000;
    int rumble_selected_row = 0; // 0:amp_low, 1:freq_low, 2:amp_high, 3:freq_high, 4:channel
    int player_slot_mode = 0;    // 0: Auto(Handheld+P1), 1..4: P1..P4
    bool controller_connected = false;
    bool is_docked = false;
    uint32_t active_style_set = 0;
    ControllerIdentity identity{};
    ExportResult last_export{};
    bool has_export_status = false;
};

class UiRenderer {
public:
    static constexpr int kLogicalWidth = 1280;
    static constexpr int kLogicalHeight = 720;

    UiRenderer() = default;
    ~UiRenderer();

    UiRenderer(const UiRenderer&) = delete;
    UiRenderer& operator=(const UiRenderer&) = delete;

    bool init() noexcept;
    void shutdown() noexcept;

    void render(
        const TelemetrySession& session,
        const RumbleController& rumble,
        const UiState& ui) noexcept;

private:
    struct GlyphAtlas {
        SDL_Texture* texture = nullptr;
        std::array<SDL_Rect, 96> rects{};
        std::array<int, 96> advances{};
        int line_height = 16;
        bool valid = false;
    };

    bool buildAtlasFromFont(TTF_Font* font, GlyphAtlas& out) noexcept;
    void destroyAtlas(GlyphAtlas& atlas) noexcept;

    void drawText(
        const GlyphAtlas& atlas,
        int x,
        int y,
        const char* text,
        SDL_Color color) noexcept;
    void drawRectFilled(int x, int y, int w, int h, SDL_Color color) noexcept;
    void drawRectOutline(int x, int y, int w, int h, SDL_Color color) noexcept;
    void drawCircleOutline(int cx, int cy, int radius, SDL_Color color) noexcept;
    void drawDisk(int cx, int cy, int radius, SDL_Color color) noexcept;
    void drawProgressBar(
        int x, int y, int w, int h, float ratio, SDL_Color bg, SDL_Color fg) noexcept;

    void drawHeader(const UiState& ui) noexcept;
    void drawFooter(const UiState& ui, const RumbleController& rumble) noexcept;

    void drawPolarTab(const TelemetrySession& session, const UiState& ui) noexcept;
    void drawPolarGraph(
        int cx,
        int cy,
        int radius,
        const char* label,
        const StickTelemetry& stick,
        float deadzone,
        bool show_heatmap) noexcept;
    void drawStickCard(
        int x,
        int y,
        int w,
        int h,
        const char* title,
        const StickTelemetry& stick,
        float deadzone) noexcept;

    void drawPollingTab(const TelemetrySession& session) noexcept;
    void drawRumbleTab(const RumbleController& rumble, const UiState& ui) noexcept;
    void drawExportTab(const TelemetrySession& session, const UiState& ui) noexcept;

    SDL_Window* window_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;
    bool ttf_inited_ = false;
    bool pl_inited_ = false;

    GlyphAtlas font_large_{};
    GlyphAtlas font_med_{};
    GlyphAtlas font_small_{};

    // Precomputed unit circle table (72 steps = 5 deg) -> zero trig per frame
    std::array<float, kCircularitySectors> cos_lut_{};
    std::array<float, kCircularitySectors> sin_lut_{};
};

} // namespace inputtest
