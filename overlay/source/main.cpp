// InputTest-Pro Companion Overlay (.ovl via libtesla)
// Leitura leve de status/drift ativo durante o jogo consumindo o perfil salvo em SD.

#define TESLA_INIT_IMPL
#include <tesla.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

constexpr const char* kActiveProfilePath = "sdmc:/config/inputtest-pro/active_profile.ini";
constexpr float kStickScale = 32767.0f;

struct ActiveProfileSummary {
    bool loaded = false;
    char controller[64] = "Sem perfil salvo";
    char layout[32] = "-";
    float left_deadzone = 0.10f;
    float left_offset_x = 0.0f;
    float left_offset_y = 0.0f;
    char left_drift[24] = "UNKNOWN";
    float left_circ_err = 0.0f;
    float right_deadzone = 0.10f;
    float right_offset_x = 0.0f;
    float right_offset_y = 0.0f;
    char right_drift[24] = "UNKNOWN";
    float right_circ_err = 0.0f;
    float hid_hz = 0.0f;
};

struct LiveStickState {
    float lx = 0.0f;
    float ly = 0.0f;
    float lmag = 0.0f;
    float rx = 0.0f;
    float ry = 0.0f;
    float rmag = 0.0f;
};

float normAxis(s32 raw) noexcept {
    if (raw > 32767) raw = 32767;
    if (raw < -32767) raw = -32767;
    return static_cast<float>(raw) / kStickScale;
}

void loadActiveProfile(ActiveProfileSummary& out) noexcept {
    out = ActiveProfileSummary{};
    std::FILE* f = std::fopen(kActiveProfilePath, "rb");
    if (!f) return;

    char line[160];
    while (std::fgets(line, sizeof(line), f)) {
        char* nl = std::strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        char* eq = std::strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        const char* key = line;
        const char* val = eq + 1;

        if (std::strcmp(key, "controller") == 0) {
            std::snprintf(out.controller, sizeof(out.controller), "%s", val);
        } else if (std::strcmp(key, "layout") == 0) {
            std::snprintf(out.layout, sizeof(out.layout), "%s", val);
        } else if (std::strcmp(key, "left_deadzone") == 0) {
            out.left_deadzone = std::strtof(val, nullptr);
        } else if (std::strcmp(key, "left_offset_x") == 0) {
            out.left_offset_x = std::strtof(val, nullptr);
        } else if (std::strcmp(key, "left_offset_y") == 0) {
            out.left_offset_y = std::strtof(val, nullptr);
        } else if (std::strcmp(key, "left_drift") == 0) {
            std::snprintf(out.left_drift, sizeof(out.left_drift), "%s", val);
        } else if (std::strcmp(key, "left_circ_err") == 0) {
            out.left_circ_err = std::strtof(val, nullptr);
        } else if (std::strcmp(key, "right_deadzone") == 0) {
            out.right_deadzone = std::strtof(val, nullptr);
        } else if (std::strcmp(key, "right_offset_x") == 0) {
            out.right_offset_x = std::strtof(val, nullptr);
        } else if (std::strcmp(key, "right_offset_y") == 0) {
            out.right_offset_y = std::strtof(val, nullptr);
        } else if (std::strcmp(key, "right_drift") == 0) {
            std::snprintf(out.right_drift, sizeof(out.right_drift), "%s", val);
        } else if (std::strcmp(key, "right_circ_err") == 0) {
            out.right_circ_err = std::strtof(val, nullptr);
        } else if (std::strcmp(key, "hid_hz") == 0) {
            out.hid_hz = std::strtof(val, nullptr);
        }
    }

    std::fclose(f);
    out.loaded = true;
}

class GuiInputMonitor : public tsl::Gui {
public:
    GuiInputMonitor() {
        padConfigureInput(1, HidNpadStyleSet_NpadStandard | HidNpadStyleTag_NpadGc);
        padInitializeDefault(&pad_);
        loadActiveProfile(profile_);
    }

    tsl::elm::Element* createUI() override {
        auto* frame = new tsl::elm::OverlayFrame("InputTest-Pro", "Monitor Rapido de Drift");
        auto* list = new tsl::elm::List();

        list->addItem(new tsl::elm::CustomDrawer([this](tsl::gfx::Renderer* r, s32 x, s32 y, s32 w, s32 h) {
            (void)w;
            (void)h;
            char buf[160];

            const tsl::Color col_text = r->a(tsl::style::color::ColorText);
            const tsl::Color col_desc = r->a(tsl::style::color::ColorDescription);
            const tsl::Color col_hi   = r->a(tsl::style::color::ColorHighlight);
            const tsl::Color col_ok   = r->a({0x4, 0xE, 0x8, 0xF});
            const tsl::Color col_warn = r->a({0xF, 0x6, 0x4, 0xF});

            r->drawString("Perfil Ativo (SD):", false, x + 6, y + 20, 17, col_hi);
            if (profile_.loaded) {
                const int hz_int = static_cast<int>(std::lround(profile_.hid_hz));
                std::snprintf(buf, sizeof(buf), "%.28s [%.14s] | %d Hz",
                              profile_.controller, profile_.layout, hz_int);
                r->drawString(buf, false, x + 6, y + 44, 15, col_text);
            } else {
                r->drawString("Execute InputTest-Pro.nro e exporte um perfil.", false, x + 6, y + 44, 14, col_desc);
            }

            // Left stick live reading
            const bool l_alert = (live_.lmag > profile_.left_deadzone);
            r->drawString("Stick Esquerdo (L):", false, x + 6, y + 84, 17, col_hi);
            std::snprintf(buf, sizeof(buf), "X:%+.3f  Y:%+.3f  Mag:%.3f  %s",
                          live_.lx, live_.ly, live_.lmag, l_alert ? "[>DZ]" : "[OK]");
            r->drawString(buf, false, x + 6, y + 108, 15, l_alert ? col_warn : col_ok);
            std::snprintf(buf, sizeof(buf), "DZ:%.2f  Off:(%+.2f,%+.2f)  Drift:%s",
                          profile_.left_deadzone, profile_.left_offset_x, profile_.left_offset_y,
                          profile_.left_drift);
            r->drawString(buf, false, x + 6, y + 130, 14, col_desc);

            // Right stick live reading
            const bool r_alert = (live_.rmag > profile_.right_deadzone);
            r->drawString("Stick Direito (R):", false, x + 6, y + 170, 17, col_hi);
            std::snprintf(buf, sizeof(buf), "X:%+.3f  Y:%+.3f  Mag:%.3f  %s",
                          live_.rx, live_.ry, live_.rmag, r_alert ? "[>DZ]" : "[OK]");
            r->drawString(buf, false, x + 6, y + 194, 15, r_alert ? col_warn : col_ok);
            std::snprintf(buf, sizeof(buf), "DZ:%.2f  Off:(%+.2f,%+.2f)  Drift:%s",
                          profile_.right_deadzone, profile_.right_offset_x, profile_.right_offset_y,
                          profile_.right_drift);
            r->drawString(buf, false, x + 6, y + 216, 14, col_desc);

            r->drawString("Nota: Apenas leitura leve. Use o .nro para calibrar.",
                          false, x + 6, y + 256, 13, col_desc);
        }), 275);

        auto* reload_item = new tsl::elm::ListItem("Recarregar active_profile.ini");
        reload_item->setClickListener([this](u64 keys) {
            if (keys & HidNpadButton_A) {
                loadActiveProfile(profile_);
                return true;
            }
            return false;
        });
        list->addItem(reload_item);

        frame->setContent(list);
        return frame;
    }

    void update() override {
        padUpdate(&pad_);
        const HidAnalogStickState sl = padGetStickPos(&pad_, 0);
        const HidAnalogStickState sr = padGetStickPos(&pad_, 1);

        live_.lx = normAxis(sl.x);
        live_.ly = normAxis(sl.y);
        live_.lmag = std::sqrt(live_.lx * live_.lx + live_.ly * live_.ly);
        live_.rx = normAxis(sr.x);
        live_.ry = normAxis(sr.y);
        live_.rmag = std::sqrt(live_.rx * live_.rx + live_.ry * live_.ry);
    }

private:
    PadState pad_{};
    ActiveProfileSummary profile_{};
    LiveStickState live_{};
};

class InputTestOverlay : public tsl::Overlay {
public:
    void initServices() override {}
    void exitServices() override {}
    void onShow() override {}
    void onHide() override {}

    std::unique_ptr<tsl::Gui> loadInitialGui() override {
        return initially<GuiInputMonitor>();
    }
};

} // namespace

int main(int argc, char** argv) {
    return tsl::loop<InputTestOverlay>(argc, argv);
}
