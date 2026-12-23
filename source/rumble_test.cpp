#include "rumble_test.hpp"
#include "telemetry.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace inputtest {

namespace {
RumbleController* g_rumble_instance = nullptr;

#ifdef __SWITCH__
HidNpadStyleTag selectPrimaryStyle(u32 style_set) noexcept {
    if (style_set & HidNpadStyleTag_NpadHandheld) return HidNpadStyleTag_NpadHandheld;
    if (style_set & HidNpadStyleTag_NpadFullKey)  return HidNpadStyleTag_NpadFullKey;
    if (style_set & HidNpadStyleTag_NpadJoyDual)  return HidNpadStyleTag_NpadJoyDual;
    if (style_set & HidNpadStyleTag_NpadJoyLeft)  return HidNpadStyleTag_NpadJoyLeft;
    if (style_set & HidNpadStyleTag_NpadJoyRight) return HidNpadStyleTag_NpadJoyRight;
    if (style_set & HidNpadStyleTag_NpadGc)       return HidNpadStyleTag_NpadGc;
    if (style_set & HidNpadStyleTag_NpadSystemExt) return HidNpadStyleTag_NpadSystemExt;
    if (style_set & HidNpadStyleTag_NpadSystem)   return HidNpadStyleTag_NpadSystem;
    return static_cast<HidNpadStyleTag>(0);
}

int expectedVibrationHandles(HidNpadStyleTag style) noexcept {
    switch (style) {
        case HidNpadStyleTag_NpadFullKey:
        case HidNpadStyleTag_NpadHandheld:
        case HidNpadStyleTag_NpadJoyDual:
        case HidNpadStyleTag_NpadHandheldLark:
        case HidNpadStyleTag_NpadSystem:
        case HidNpadStyleTag_NpadSystemExt:
            return 2;
        case HidNpadStyleTag_NpadJoyLeft:
        case HidNpadStyleTag_NpadJoyRight:
        case HidNpadStyleTag_NpadGc:
        case HidNpadStyleTag_NpadPalma:
        case HidNpadStyleTag_NpadLark:
        case HidNpadStyleTag_NpadLucia:
        case HidNpadStyleTag_NpadLagon:
            return 1;
        default:
            return 0;
    }
}
#endif

} // namespace

RumbleParams sanitizeRumbleParams(const RumbleParams& params) noexcept {
    RumbleParams out = params;
    out.amp_low = clampFloat(out.amp_low, kRumbleMinAmp, kRumbleMaxAmp);
    out.amp_high = clampFloat(out.amp_high, kRumbleMinAmp, kRumbleMaxAmp);
    out.freq_low = clampFloat(out.freq_low, kRumbleMinFreqLow, kRumbleMaxFreqLow);
    out.freq_high = clampFloat(out.freq_high, kRumbleMinFreqHigh, kRumbleMaxFreqHigh);
    return out;
}

bool evaluateRumblePattern(
    RumblePattern pattern,
    uint64_t elapsed_us,
    const RumbleParams& base_params,
    RumbleParams& out_frame) noexcept {
    out_frame = sanitizeRumbleParams(base_params);

    switch (pattern) {
        case RumblePattern::Stopped:
            out_frame.amp_low = 0.0f;
            out_frame.amp_high = 0.0f;
            return false;

        case RumblePattern::ShortPulse: {
            constexpr uint64_t kPulseDurationUs = 120000ULL; // 120 ms
            if (elapsed_us >= kPulseDurationUs) {
                out_frame.amp_low = 0.0f;
                out_frame.amp_high = 0.0f;
                return false;
            }
            return true;
        }

        case RumblePattern::DoubleTap: {
            // 80ms ON -> 90ms OFF -> 80ms ON
            if (elapsed_us < 80000ULL) {
                return true;
            }
            if (elapsed_us < 170000ULL) {
                out_frame.amp_low = 0.0f;
                out_frame.amp_high = 0.0f;
                return true;
            }
            if (elapsed_us < 250000ULL) {
                return true;
            }
            out_frame.amp_low = 0.0f;
            out_frame.amp_high = 0.0f;
            return false;
        }

        case RumblePattern::FreqSweep: {
            constexpr uint64_t kSweepDurationUs = 2400000ULL; // 2.4s sweep
            if (elapsed_us >= kSweepDurationUs) {
                out_frame.amp_low = 0.0f;
                out_frame.amp_high = 0.0f;
                return false;
            }
            const float t = static_cast<float>(elapsed_us) / static_cast<float>(kSweepDurationUs);
            out_frame.freq_low =
                kRumbleMinFreqLow + t * (kRumbleMaxFreqLow - kRumbleMinFreqLow);
            out_frame.freq_high =
                kRumbleMinFreqHigh + t * (kRumbleMaxFreqHigh - kRumbleMinFreqHigh);
            // Smooth fade-in/out envelope to avoid abrupt mechanical clicks
            const float env = (t < 0.1f) ? (t / 0.1f) : ((t > 0.9f) ? ((1.0f - t) / 0.1f) : 1.0f);
            out_frame.amp_low *= env;
            out_frame.amp_high *= env;
            return true;
        }

        case RumblePattern::Continuous: {
            if (elapsed_us >= kRumbleMaxContinuousUs) {
                out_frame.amp_low = 0.0f;
                out_frame.amp_high = 0.0f;
                return false;
            }
            return true;
        }
    }

    return false;
}

RumbleController::~RumbleController() {
    stopAll();
    if (g_rumble_instance == this) {
        g_rumble_instance = nullptr;
    }
}

void RumbleController::registerGlobalInstance(RumbleController* instance) noexcept {
    g_rumble_instance = instance;
}

void RumbleController::emergencyStopGlobal() noexcept {
    if (g_rumble_instance != nullptr) {
        g_rumble_instance->stopAll();
    }
}

void RumbleController::setParams(const RumbleParams& params) noexcept {
    params_ = sanitizeRumbleParams(params);
}

#ifdef __SWITCH__
void RumbleController::configureForPad(HidNpadIdType npad_id, u32 style_set) noexcept {
    const HidNpadStyleTag primary = selectPrimaryStyle(style_set);
    if (npad_id == active_npad_id_ && primary == active_style_ && handle_count_ > 0) {
        bool perm = true;
        if (R_SUCCEEDED(hidIsVibrationPermitted(&perm))) {
            system_permitted_ = perm;
        }
        return;
    }

    // Stop previous controller cleanly before switching handles
    stopAll();

    active_npad_id_ = npad_id;
    active_style_ = primary;
    handle_count_ = 0;
    statuses_[0] = ActuatorStatus{};
    statuses_[1] = ActuatorStatus{};
    handles_[0].type_value = 0;
    handles_[1].type_value = 0;

    bool perm = true;
    if (R_SUCCEEDED(hidIsVibrationPermitted(&perm))) {
        system_permitted_ = perm;
    }

    const int wanted = expectedVibrationHandles(primary);
    if (wanted <= 0) {
        std::snprintf(status_msg_, sizeof(status_msg_),
                      "Controle atual sem atuadores de vibracao mapeados.");
        return;
    }

    Result rc = hidInitializeVibrationDevices(handles_.data(), wanted, npad_id, primary);
    if (R_FAILED(rc) && wanted == 2) {
        // Fallback for third-party / adapter controllers that only expose 1 actuator
        rc = hidInitializeVibrationDevices(handles_.data(), 1, npad_id, primary);
        if (R_SUCCEEDED(rc)) {
            handle_count_ = 1;
        }
    } else if (R_SUCCEEDED(rc)) {
        handle_count_ = wanted;
    }

    if (handle_count_ == 0) {
        statuses_[0].kind = ActuatorKind::Unsupported;
        statuses_[0].last_result = rc;
        std::snprintf(status_msg_, sizeof(status_msg_),
                      "Vibracao indisponivel/nao suportada (0x%X).", rc);
        return;
    }

    int usable = 0;
    for (int i = 0; i < handle_count_; ++i) {
        HidVibrationDeviceInfo info{};
        Result info_rc = hidGetVibrationDeviceInfo(handles_[i], &info);
        statuses_[i].initialized = true;
        statuses_[i].last_result = info_rc;
        if (R_SUCCEEDED(info_rc)) {
            statuses_[i].position = info.position;
            if (info.type == HidVibrationDeviceType_LinearResonantActuator) {
                statuses_[i].kind = ActuatorKind::LinearResonant;
                ++usable;
            } else if (info.type == HidVibrationDeviceType_GcErm) {
                statuses_[i].kind = ActuatorKind::GcErm;
                ++usable;
            } else {
                statuses_[i].kind = ActuatorKind::Unsupported;
            }
        } else {
            // Some third-party controllers accept send even if DeviceInfo returns fallback
            statuses_[i].kind = ActuatorKind::Unsupported;
        }
    }

    if (!system_permitted_) {
        std::snprintf(status_msg_, sizeof(status_msg_),
                      "Vibracao desativada nas Configuracoes do Sistema.");
    } else if (usable > 0) {
        std::snprintf(status_msg_, sizeof(status_msg_),
                      "%d atuador(es) pronto(s). Use +/- para Stop All.", usable);
    } else {
        std::snprintf(status_msg_, sizeof(status_msg_),
                      "Controle terceiro/adaptador: HD Rumble limitado ou ausente.");
    }
}
#endif

void RumbleController::triggerPattern(RumblePattern pattern, uint64_t now_us) noexcept {
    params_ = sanitizeRumbleParams(params_);
    if (pattern == RumblePattern::Stopped) {
        stopAll();
        return;
    }

    if (!system_permitted_) {
        std::snprintf(status_msg_, sizeof(status_msg_),
                      "Bloqueado: ative Vibracao nas Configuracoes do Switch.");
        stopAll();
        return;
    }

    active_pattern_ = pattern;
    pattern_start_us_ = now_us;

    RumbleParams frame{};
    const bool keep_going = evaluateRumblePattern(active_pattern_, 0, params_, frame);
    applyFrame(frame, keep_going);
    if (!keep_going) {
        active_pattern_ = RumblePattern::Stopped;
    }
}

void RumbleController::update(uint64_t now_us) noexcept {
    if (active_pattern_ == RumblePattern::Stopped) {
        return;
    }

    const uint64_t elapsed_us = (now_us >= pattern_start_us_) ? (now_us - pattern_start_us_) : 0ULL;
    RumbleParams frame{};
    const bool keep_going = evaluateRumblePattern(active_pattern_, elapsed_us, params_, frame);
    if (!keep_going) {
        stopAll();
        return;
    }
    applyFrame(frame, true);
}

void RumbleController::applyFrame(const RumbleParams& frame, bool active) noexcept {
#ifdef __SWITCH__
    if (handle_count_ <= 0) {
        return;
    }

    const RumbleParams safe = sanitizeRumbleParams(frame);
    HidVibrationValue zero_val{};
    zero_val.amp_low = 0.0f;
    zero_val.freq_low = kRumbleDefaultFreqLow;
    zero_val.amp_high = 0.0f;
    zero_val.freq_high = kRumbleDefaultFreqHigh;

    HidVibrationValue active_val{};
    active_val.amp_low = safe.amp_low;
    active_val.freq_low = safe.freq_low;
    active_val.amp_high = safe.amp_high;
    active_val.freq_high = safe.freq_high;

    for (int i = 0; i < handle_count_; ++i) {
        if (!statuses_[i].initialized) continue;

        bool enable_this = active;
        if (handle_count_ == 2) {
            if (safe.channel == RumbleChannel::Left && i == 1) enable_this = false;
            if (safe.channel == RumbleChannel::Right && i == 0) enable_this = false;
        }

        if (statuses_[i].kind == ActuatorKind::GcErm) {
            const bool want_spin = enable_this && (safe.amp_low > 0.05f || safe.amp_high > 0.05f);
            statuses_[i].last_result = hidSendVibrationGcErmCommand(
                handles_[i],
                want_spin ? HidVibrationGcErmCommand_Start : HidVibrationGcErmCommand_StopHard);
        } else if (statuses_[i].kind == ActuatorKind::LinearResonant) {
            statuses_[i].last_result =
                hidSendVibrationValue(handles_[i], enable_this ? &active_val : &zero_val);
        } else {
            // Third-party fallback: try sending safely only if handle was initialized
            statuses_[i].last_result =
                hidSendVibrationValue(handles_[i], enable_this ? &active_val : &zero_val);
        }
    }
#else
    (void)frame;
    (void)active;
#endif
}

void RumbleController::stopAll() noexcept {
    active_pattern_ = RumblePattern::Stopped;
#ifdef __SWITCH__
    if (handle_count_ <= 0) {
        return;
    }

    HidVibrationValue zero_val{};
    zero_val.amp_low = 0.0f;
    zero_val.freq_low = kRumbleDefaultFreqLow;
    zero_val.amp_high = 0.0f;
    zero_val.freq_high = kRumbleDefaultFreqHigh;

    for (int i = 0; i < handle_count_; ++i) {
        if (!statuses_[i].initialized) continue;
        if (statuses_[i].kind == ActuatorKind::GcErm) {
            hidSendVibrationGcErmCommand(handles_[i], HidVibrationGcErmCommand_StopHard);
        } else {
            hidSendVibrationValue(handles_[i], &zero_val);
        }
    }
#endif
}

} // namespace inputtest
