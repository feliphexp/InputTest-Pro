#pragma once

#include <array>
#include <cstdint>

#ifdef __SWITCH__
#include <switch.h>
#endif

namespace inputtest {

// Safe operating bounds for Switch LRA (HD Rumble) testing
constexpr float kRumbleMinAmp = 0.0f;
constexpr float kRumbleMaxAmp = 1.0f;
constexpr float kRumbleMinFreqLow = 45.0f;
constexpr float kRumbleMaxFreqLow = 320.0f;
constexpr float kRumbleDefaultFreqLow = 160.0f;
constexpr float kRumbleMinFreqHigh = 85.0f;
constexpr float kRumbleMaxFreqHigh = 640.0f;
constexpr float kRumbleDefaultFreqHigh = 320.0f;
constexpr uint64_t kRumbleMaxContinuousUs = 8000000ULL; // 8s thermal/comfort safety cutoff

enum class RumbleChannel : uint8_t {
    Left = 0,
    Right,
    Both
};

enum class RumblePattern : uint8_t {
    Stopped = 0,
    ShortPulse,
    DoubleTap,
    FreqSweep,
    Continuous
};

enum class ActuatorKind : uint8_t {
    None = 0,
    LinearResonant, // HD Rumble LRA
    GcErm,          // GameCube ERM motor
    Unsupported     // Third-party / adapter without standard vibration support
};

struct RumbleParams {
    float amp_low = 0.35f;
    float freq_low = kRumbleDefaultFreqLow;
    float amp_high = 0.35f;
    float freq_high = kRumbleDefaultFreqHigh;
    RumbleChannel channel = RumbleChannel::Both;
};

struct ActuatorStatus {
    bool initialized = false;
    ActuatorKind kind = ActuatorKind::None;
    uint32_t position = 0; // 0=None, 1=Left, 2=Right
    uint32_t last_result = 0;
};

// Pure helper (host-testable): clamps parameters into safe hardware bounds
RumbleParams sanitizeRumbleParams(const RumbleParams& params) noexcept;

// Pure helper (host-testable): evaluates active pattern output at elapsed_us
bool evaluateRumblePattern(
    RumblePattern pattern,
    uint64_t elapsed_us,
    const RumbleParams& base_params,
    RumbleParams& out_frame) noexcept;

class RumbleController {
public:
    RumbleController() = default;
    ~RumbleController();

    RumbleController(const RumbleController&) = delete;
    RumbleController& operator=(const RumbleController&) = delete;

#ifdef __SWITCH__
    // Re-initializes handles whenever active npad_id or style changes
    void configureForPad(HidNpadIdType npad_id, u32 style_set) noexcept;
#endif

    void setParams(const RumbleParams& params) noexcept;
    const RumbleParams& params() const noexcept { return params_; }
    RumbleParams& mutableParams() noexcept { return params_; }

    void triggerPattern(RumblePattern pattern, uint64_t now_us) noexcept;
    void update(uint64_t now_us) noexcept;

    // Immediate fail-safe stop of all actuators
    void stopAll() noexcept;

    RumblePattern activePattern() const noexcept { return active_pattern_; }
    bool isVibrating() const noexcept { return active_pattern_ != RumblePattern::Stopped; }
    bool isSystemPermitted() const noexcept { return system_permitted_; }
    int actuatorCount() const noexcept { return handle_count_; }
    const ActuatorStatus& actuatorStatus(int idx) const noexcept {
        return statuses_[(idx == 1) ? 1 : 0];
    }
    const char* statusMessage() const noexcept { return status_msg_; }

    // Global emergency hook so exit() / atexit() guarantees zeroed vibration
    static void registerGlobalInstance(RumbleController* instance) noexcept;
    static void emergencyStopGlobal() noexcept;

private:
    void applyFrame(const RumbleParams& frame, bool active) noexcept;

    RumbleParams params_{};
    RumblePattern active_pattern_ = RumblePattern::Stopped;
    uint64_t pattern_start_us_ = 0;

    bool system_permitted_ = true;
    int handle_count_ = 0;
    std::array<ActuatorStatus, 2> statuses_{};
    char status_msg_[96] = "Pronto";

#ifdef __SWITCH__
    HidNpadIdType active_npad_id_ = HidNpadIdType_No1;
    HidNpadStyleTag active_style_ = static_cast<HidNpadStyleTag>(0);
    std::array<HidVibrationDeviceHandle, 2> handles_{};
#endif
};

} // namespace inputtest
