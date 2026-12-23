#include "profile_exporter.hpp"
#include "rumble_test.hpp"
#include "telemetry.hpp"
#include "ui_renderer.hpp"

#include <switch.h>

#include <cstdio>
#include <cstdlib>
#include <ctime>

namespace {

using namespace inputtest;

// Static fixed-budget objects (zero dynamic allocations in main loop)
TelemetrySession g_session{};
RumbleController g_rumble{};
UiRenderer g_renderer{};
UiState g_ui{};

bool g_exit_requested = false;
AppletHookCookie g_applet_cookie{};

void onExitCleanup() {
    RumbleController::emergencyStopGlobal();
}

void onAppletHook(AppletHookType hook, void* /*param*/) {
    switch (hook) {
        case AppletHookType_OnFocusState: {
            if (appletGetFocusState() != AppletFocusState_InFocus) {
                // Immediately silence actuators if HOME menu / overlay takes focus
                RumbleController::emergencyStopGlobal();
            }
            break;
        }
        case AppletHookType_OnOperationMode: {
            g_ui.is_docked = (appletGetOperationMode() == AppletOperationMode_Console);
            RumbleController::emergencyStopGlobal();
            break;
        }
        case AppletHookType_OnExitRequest: {
            RumbleController::emergencyStopGlobal();
            g_exit_requested = true;
            break;
        }
        default:
            break;
    }
}

void initializePadForSlot(PadState& pad, int slot_mode) {
    switch (slot_mode) {
        case 1: padInitialize(&pad, HidNpadIdType_No1); break;
        case 2: padInitialize(&pad, HidNpadIdType_No2); break;
        case 3: padInitialize(&pad, HidNpadIdType_No3); break;
        case 4: padInitialize(&pad, HidNpadIdType_No4); break;
        default:
            padInitializeDefault(&pad); // HidNpadIdType_No1 + HidNpadIdType_Handheld
            break;
    }
}

HidNpadIdType resolveActiveNpadId(const PadState& pad, int slot_mode) {
    if (slot_mode >= 1 && slot_mode <= 4) {
        return static_cast<HidNpadIdType>(HidNpadIdType_No1 + (slot_mode - 1));
    }
    if (padIsHandheld(&pad)) {
        return HidNpadIdType_Handheld;
    }
    return HidNpadIdType_No1;
}

void updateControllerIdentity(const PadState& pad, UiState& ui) {
    const u32 style = padGetStyleSet(&pad);
    ui.active_style_set = style;
    ui.controller_connected = padIsConnected(&pad);
    ui.identity.player_slot = ui.player_slot_mode;
    ui.identity.handheld = padIsHandheld(&pad);

    const char* name = "Desconectado";
    const char* layout = "unknown";

    if (style & HidNpadStyleTag_NpadHandheld) {
        name = "Handheld Joy-Con";
        layout = "handheld";
    } else if (style & HidNpadStyleTag_NpadFullKey) {
        name = "Pro / FullKey";
        layout = "pro_fullkey";
    } else if (style & HidNpadStyleTag_NpadJoyDual) {
        name = "Joy-Con Dual";
        layout = "joycon_dual";
    } else if (style & HidNpadStyleTag_NpadJoyLeft) {
        name = "Joy-Con Left";
        layout = "joycon_left";
    } else if (style & HidNpadStyleTag_NpadJoyRight) {
        name = "Joy-Con Right";
        layout = "joycon_right";
    } else if (style & HidNpadStyleTag_NpadGc) {
        name = "GameCube";
        layout = "gamecube";
    } else if (style & (HidNpadStyleTag_NpadSystemExt | HidNpadStyleTag_NpadSystem)) {
        name = "Generic / BT";
        layout = "generic_bt";
    }

    std::snprintf(ui.identity.display_name, sizeof(ui.identity.display_name), "%s", name);
    std::snprintf(ui.identity.layout_tag, sizeof(ui.identity.layout_tag), "%s", layout);

    char raw_slug[64];
    if (ui.player_slot_mode == 0) {
        std::snprintf(raw_slug, sizeof(raw_slug), "%s", layout);
    } else {
        std::snprintf(raw_slug, sizeof(raw_slug), "%s_p%d", layout, ui.player_slot_mode);
    }
    sanitizeSlug(raw_slug, ui.identity.slug, sizeof(ui.identity.slug));
}

} // namespace

int main(int /*argc*/, char* /*argv*/[]) {
    RumbleController::registerGlobalInstance(&g_rumble);
    std::atexit(onExitCleanup);

    appletHook(&g_applet_cookie, onAppletHook, nullptr);
    g_ui.is_docked = (appletGetOperationMode() == AppletOperationMode_Console);

    // Support up to 8 players + Pro/Handheld/Joy-Con/GC/Generic/Mission Control styles
    padConfigureInput(
        8,
        HidNpadStyleSet_NpadStandard |
        HidNpadStyleTag_NpadGc |
        HidNpadStyleTag_NpadSystemExt |
        HidNpadStyleTag_NpadSystem);

    PadState pad{};
    initializePadForSlot(pad, g_ui.player_slot_mode);

    PadRepeater dpad_repeater{};
    padRepeaterInitialize(&dpad_repeater, 18, 4);

    if (!g_renderer.init()) {
        appletUnhook(&g_applet_cookie);
        return 1;
    }

    const u64 tick_freq = armGetSystemTickFreq();
    const u64 start_tick = armGetSystemTick();

    while (appletMainLoop() && !g_exit_requested) {
        padUpdate(&pad);
        const u64 now_tick = armGetSystemTick();
        const uint64_t now_us = ticksToUs(now_tick - start_tick, tick_freq);

        const u64 k_down = padGetButtonsDown(&pad);
        const u64 k_held = padGetButtons(&pad);

        padRepeaterUpdate(
            &dpad_repeater,
            k_held & (HidNpadButton_Up | HidNpadButton_Down | HidNpadButton_Left | HidNpadButton_Right));
        const u64 k_rep = k_down | padRepeaterGetButtons(&dpad_repeater);

        // Refresh active controller identity & vibration device handles
        updateControllerIdentity(pad, g_ui);
        const HidNpadIdType active_id = resolveActiveNpadId(pad, g_ui.player_slot_mode);
        if (g_ui.controller_connected) {
            g_rumble.configureForPad(active_id, g_ui.active_style_set);
        } else {
            g_rumble.stopAll();
        }

        // Immediate fail-safe STOP ALL on Minus (always) or Plus (if vibrating, stop first; else exit)
        if (k_down & HidNpadButton_Minus) {
            g_rumble.stopAll();
        }
        if (k_down & HidNpadButton_Plus) {
            if (g_rumble.isVibrating()) {
                g_rumble.stopAll();
            } else {
                g_rumble.stopAll();
                break;
            }
        }

        // Tab switching via L / R (always stops active rumble when leaving Rumble tab)
        if (k_down & HidNpadButton_R) {
            if (g_ui.active_tab == UiTab::Rumble) g_rumble.stopAll();
            g_ui.active_tab = static_cast<UiTab>(
                (static_cast<uint8_t>(g_ui.active_tab) + 1) %
                static_cast<uint8_t>(UiTab::Count));
        } else if (k_down & HidNpadButton_L) {
            if (g_ui.active_tab == UiTab::Rumble) g_rumble.stopAll();
            g_ui.active_tab = static_cast<UiTab>(
                (static_cast<uint8_t>(g_ui.active_tab) + static_cast<uint8_t>(UiTab::Count) - 1) %
                static_cast<uint8_t>(UiTab::Count));
        }

        // Read analog sticks & GC triggers safely within bounds
        const HidAnalogStickState stick_l = padGetStickPos(&pad, 0);
        const HidAnalogStickState stick_r = padGetStickPos(&pad, 1);

        InputSnapshot snap{};
        snap.buttons = k_held;
        snap.lx = stick_l.x;
        snap.ly = stick_l.y;
        snap.rx = stick_r.x;
        snap.ry = stick_r.y;
        if (g_ui.active_style_set & HidNpadStyleTag_NpadGc) {
            snap.gc_l = padGetGcTriggerPos(&pad, 0);
            snap.gc_r = padGetGcTriggerPos(&pad, 1);
        }

        // Always update telemetry in fixed pre-allocated ring buffers
        g_session.left_stick.update(stick_l.x, stick_l.y, now_us, g_session.deadzone);
        g_session.right_stick.update(stick_r.x, stick_r.y, now_us, g_session.deadzone);
        g_session.polling.recordSample(now_us, snap);

        // Per-tab controls
        switch (g_ui.active_tab) {
            case UiTab::Polar: {
                if (k_rep & HidNpadButton_Up) {
                    g_session.deadzone = clampFloat(g_session.deadzone + 0.01f, kMinDeadzone, kMaxDeadzone);
                }
                if (k_rep & HidNpadButton_Down) {
                    g_session.deadzone = clampFloat(g_session.deadzone - 0.01f, kMinDeadzone, kMaxDeadzone);
                }
                if (k_down & HidNpadButton_X) {
                    g_session.left_stick.startDriftTest(now_us, g_ui.drift_duration_ms);
                    g_session.right_stick.startDriftTest(now_us, g_ui.drift_duration_ms);
                }
                if (k_down & HidNpadButton_Y) {
                    g_session.left_stick.resetCircularity();
                    g_session.right_stick.resetCircularity();
                    g_session.left_stick.resetSnapback();
                    g_session.right_stick.resetSnapback();
                    g_session.left_stick.resetHeatmap();
                    g_session.right_stick.resetHeatmap();
                }
                if (k_down & HidNpadButton_ZL) {
                    // Toggle heatmap or cycle drift duration (3s -> 4s -> 5s)
                    if (g_ui.drift_duration_ms == 3000) g_ui.drift_duration_ms = 4000;
                    else if (g_ui.drift_duration_ms == 4000) g_ui.drift_duration_ms = 5000;
                    else g_ui.drift_duration_ms = 3000;
                }
                if (k_down & HidNpadButton_ZR) {
                    g_ui.show_heatmap = !g_ui.show_heatmap;
                }
                break;
            }

            case UiTab::Polling: {
                if (k_down & HidNpadButton_Y) {
                    g_session.polling.reset();
                }
                break;
            }

            case UiTab::Rumble: {
                if (k_down & HidNpadButton_Up) {
                    g_ui.rumble_selected_row = (g_ui.rumble_selected_row + 4) % 5;
                }
                if (k_down & HidNpadButton_Down) {
                    g_ui.rumble_selected_row = (g_ui.rumble_selected_row + 1) % 5;
                }

                const int delta_dir = (k_rep & HidNpadButton_Right) ? 1 : ((k_rep & HidNpadButton_Left) ? -1 : 0);
                if (delta_dir != 0) {
                    RumbleParams p = g_rumble.params();
                    switch (g_ui.rumble_selected_row) {
                        case 0: p.amp_low += 0.05f * static_cast<float>(delta_dir); break;
                        case 1: p.freq_low += 5.0f * static_cast<float>(delta_dir); break;
                        case 2: p.amp_high += 0.05f * static_cast<float>(delta_dir); break;
                        case 3: p.freq_high += 10.0f * static_cast<float>(delta_dir); break;
                        case 4: {
                            int ch = (static_cast<int>(p.channel) + delta_dir + 3) % 3;
                            p.channel = static_cast<RumbleChannel>(ch);
                            break;
                        }
                        default: break;
                    }
                    g_rumble.setParams(p);
                }

                if (k_down & HidNpadButton_A) {
                    g_rumble.triggerPattern(RumblePattern::ShortPulse, now_us);
                } else if (k_down & HidNpadButton_X) {
                    g_rumble.triggerPattern(RumblePattern::DoubleTap, now_us);
                } else if (k_down & HidNpadButton_Y) {
                    g_rumble.triggerPattern(RumblePattern::FreqSweep, now_us);
                } else if (k_down & HidNpadButton_ZR) {
                    g_rumble.triggerPattern(RumblePattern::Continuous, now_us);
                }
                break;
            }

            case UiTab::Export: {
                if (k_down & HidNpadButton_A) {
                    const uint64_t ts = static_cast<uint64_t>(std::time(nullptr));
                    g_ui.last_export = exportControllerProfile(
                        kDefaultConfigBaseDir, g_ui.identity, g_session, ts);
                    g_ui.has_export_status = true;
                } else if (k_down & HidNpadButton_X) {
                    const uint64_t ts = static_cast<uint64_t>(std::time(nullptr));
                    g_ui.last_export = backupAndResetProfile(
                        kDefaultConfigBaseDir, g_ui.identity, ts);
                    g_ui.has_export_status = true;
                } else if (k_down & HidNpadButton_Y) {
                    g_rumble.stopAll();
                    g_ui.player_slot_mode = (g_ui.player_slot_mode + 1) % 5;
                    initializePadForSlot(pad, g_ui.player_slot_mode);
                    g_session.resetAll();
                }
                break;
            }

            default:
                break;
        }

        // Update active rumble pattern (handles auto-cutoff / sweeps / stop)
        g_rumble.update(now_us);

        // Render UI
        g_renderer.render(g_session, g_rumble, g_ui);
    }

    // Guaranteed clean shutdown with zeroed vibration
    g_rumble.stopAll();
    g_renderer.shutdown();
    appletUnhook(&g_applet_cookie);
    return 0;
}
