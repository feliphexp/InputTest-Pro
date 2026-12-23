#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace inputtest {

// -----------------------------------------------------------------------------
// Compile-time fixed memory budgets (zero dynamic allocations per frame)
// -----------------------------------------------------------------------------
constexpr std::size_t kTrailCapacity = 180;
constexpr std::size_t kSnapbackHistoryCapacity = 32;
constexpr std::size_t kCircularitySectors = 72; // 5 degrees per sector
constexpr std::size_t kHeatmapGridSize = 24;
constexpr std::size_t kPollingBufferCapacity = 512;

constexpr int32_t kStickRawMax = 32767;
constexpr float kDefaultDeadzone = 0.10f;
constexpr float kMinDeadzone = 0.01f;
constexpr float kMaxDeadzone = 0.45f;

// -----------------------------------------------------------------------------
// Static pre-allocated ring buffer (zero heap allocations)
// -----------------------------------------------------------------------------
template <typename T, std::size_t Capacity>
class StaticRingBuffer {
public:
    static_assert(Capacity > 0, "Capacity must be > 0");

    void clear() noexcept {
        head_ = 0;
        count_ = 0;
    }

    void push(const T& item) noexcept {
        data_[head_] = item;
        head_ = (head_ + 1) % Capacity;
        if (count_ < Capacity) {
            ++count_;
        }
    }

    std::size_t size() const noexcept { return count_; }
    constexpr std::size_t capacity() const noexcept { return Capacity; }
    bool empty() const noexcept { return count_ == 0; }
    bool full() const noexcept { return count_ == Capacity; }

    // index 0 = oldest item, size()-1 = newest item
    const T& at_oldest(std::size_t index) const noexcept {
        const std::size_t start = (count_ == Capacity) ? head_ : 0;
        return data_[(start + index) % Capacity];
    }

    const T& latest() const noexcept {
        const std::size_t idx = (head_ + Capacity - 1) % Capacity;
        return data_[idx];
    }

private:
    std::array<T, Capacity> data_{};
    std::size_t head_ = 0;
    std::size_t count_ = 0;
};

// -----------------------------------------------------------------------------
// Pure math & timing helpers (host-testable)
// -----------------------------------------------------------------------------
float normalizeStickAxis(int32_t raw) noexcept;
float clampFloat(float value, float min_v, float max_v) noexcept;
uint64_t ticksToUs(uint64_t delta_ticks, uint64_t tick_freq_hz) noexcept;

struct StickSample {
    int32_t raw_x = 0;
    int32_t raw_y = 0;
    float x = 0.0f;          // [-1.0, 1.0]
    float y = 0.0f;          // [-1.0, 1.0]
    float magnitude = 0.0f;  // radial distance from (0,0)
    float angle_rad = 0.0f;  // atan2(y, x)
    uint64_t timestamp_us = 0;
};

// -----------------------------------------------------------------------------
// Drift Analyzer (rest-state sampling, e.g., 3-5 seconds hands-off)
// -----------------------------------------------------------------------------
enum class DriftState : uint8_t {
    Idle = 0,
    Sampling,
    Completed
};

enum class DriftSeverity : uint8_t {
    None = 0,
    Mild,
    Moderate,
    Severe
};

struct DriftReport {
    DriftState state = DriftState::Idle;
    DriftSeverity severity = DriftSeverity::None;
    uint32_t sample_count = 0;
    uint32_t elapsed_ms = 0;
    uint32_t target_ms = 4000;
    float offset_x = 0.0f;
    float offset_y = 0.0f;
    float offset_magnitude = 0.0f;
    float mean_magnitude = 0.0f;
    float peak_magnitude = 0.0f;
    float jitter_rms = 0.0f;
    float pct_outside_deadzone = 0.0f;
};

class DriftAnalyzer {
public:
    void reset() noexcept;
    void start(uint64_t now_us, uint32_t duration_ms = 4000) noexcept;
    void update(const StickSample& sample, float deadzone) noexcept;

    bool isSampling() const noexcept { return state_ == DriftState::Sampling; }
    bool isCompleted() const noexcept { return state_ == DriftState::Completed; }
    DriftReport report() const noexcept;

private:
    DriftState state_ = DriftState::Idle;
    uint64_t start_us_ = 0;
    uint64_t last_us_ = 0;
    uint32_t target_ms_ = 4000;
    uint32_t sample_count_ = 0;
    uint32_t outside_dz_count_ = 0;
    double sum_x_ = 0.0;
    double sum_y_ = 0.0;
    double sum_x2_ = 0.0;
    double sum_y2_ = 0.0;
    double sum_mag_ = 0.0;
    float peak_mag_ = 0.0f;
};

// -----------------------------------------------------------------------------
// Snapback Detector (detects 100% -> 0% -> -X% opposite-side overshoot)
// -----------------------------------------------------------------------------
struct SnapbackEvent {
    float peak_deflection = 0.0f;     // [0.85, 1.42]
    float overshoot_magnitude = 0.0f; // opposite-side overshoot [0.0, 1.0]
    float return_time_ms = 0.0f;      // release -> overshoot peak in ms
    float axis_angle_deg = 0.0f;      // initial deflection direction in deg
    float overshoot_x = 0.0f;
    float overshoot_y = 0.0f;
    uint64_t timestamp_us = 0;
};

class SnapbackDetector {
public:
    static constexpr float kArmThreshold = 0.85f;
    static constexpr float kReleaseThreshold = 0.70f;
    static constexpr float kMinReportableOvershoot = 0.025f;
    static constexpr uint64_t kMaxReturnWindowUs = 220000ULL;    // 220 ms
    static constexpr uint64_t kOvershootWindowUs = 160000ULL;    // 160 ms

    void reset() noexcept;
    void update(const StickSample& sample) noexcept;

    const StaticRingBuffer<SnapbackEvent, kSnapbackHistoryCapacity>& history() const noexcept {
        return history_;
    }
    uint32_t totalEvents() const noexcept { return total_events_; }
    float worstOvershoot() const noexcept { return worst_overshoot_; }
    bool hasLastEvent() const noexcept { return !history_.empty(); }
    SnapbackEvent lastEvent() const noexcept {
        return history_.empty() ? SnapbackEvent{} : history_.latest();
    }

private:
    enum class Phase : uint8_t {
        Idle = 0,
        Armed,
        Returning,
        MeasuringOvershoot
    };

    void finalizeOvershoot(uint64_t now_us) noexcept;

    Phase phase_ = Phase::Idle;
    float peak_mag_ = 0.0f;
    float dir_x_ = 0.0f;
    float dir_y_ = 0.0f;
    float axis_angle_deg_ = 0.0f;
    uint64_t release_start_us_ = 0;
    uint64_t zero_cross_us_ = 0;

    float cur_overshoot_ = 0.0f;
    float cur_overshoot_x_ = 0.0f;
    float cur_overshoot_y_ = 0.0f;
    uint64_t cur_overshoot_peak_us_ = 0;

    uint32_t total_events_ = 0;
    float worst_overshoot_ = 0.0f;
    StaticRingBuffer<SnapbackEvent, kSnapbackHistoryCapacity> history_{};
};

// -----------------------------------------------------------------------------
// Circularity Analyzer (360-degree radial accuracy against unit circle)
// -----------------------------------------------------------------------------
struct CircularityReport {
    uint32_t sectors_covered = 0;
    uint32_t total_sectors = kCircularitySectors;
    float coverage_pct = 0.0f;
    float avg_error_pct = 0.0f;
    float max_error_pct = 0.0f;
    float mean_radius = 0.0f;
    float min_radius = 0.0f;
    float max_radius = 0.0f;
    float avg_overshoot_pct = 0.0f;
    float avg_undershoot_pct = 0.0f;
};

class CircularityAnalyzer {
public:
    static constexpr float kEngageMinRadius = 0.55f;

    void reset() noexcept;
    void update(const StickSample& sample) noexcept;

    CircularityReport report() const noexcept;
    const std::array<float, kCircularitySectors>& sectorMaxRadii() const noexcept {
        return sector_max_;
    }

private:
    std::array<float, kCircularitySectors> sector_max_{};
};

// -----------------------------------------------------------------------------
// Noise Heatmap (fixed 24x24 center-focused density map)
// -----------------------------------------------------------------------------
class NoiseHeatmap {
public:
    static constexpr float kCenterRange = 0.30f; // [-0.30, +0.30] around center

    void reset() noexcept;
    void update(const StickSample& sample) noexcept;

    uint16_t cell(std::size_t gx, std::size_t gy) const noexcept {
        return grid_[gy * kHeatmapGridSize + gx];
    }
    uint16_t maxHits() const noexcept { return max_hits_; }

private:
    std::array<uint16_t, kHeatmapGridSize * kHeatmapGridSize> grid_{};
    uint16_t max_hits_ = 0;
};

// -----------------------------------------------------------------------------
// Per-stick combined telemetry
// -----------------------------------------------------------------------------
class StickTelemetry {
public:
    void resetAll() noexcept;
    void resetCircularity() noexcept { circularity_.reset(); }
    void resetSnapback() noexcept { snapback_.reset(); }
    void resetHeatmap() noexcept { heatmap_.reset(); }
    void startDriftTest(uint64_t now_us, uint32_t duration_ms = 4000) noexcept {
        drift_.start(now_us, duration_ms);
    }

    void update(int32_t raw_x, int32_t raw_y, uint64_t timestamp_us, float deadzone) noexcept;

    const StickSample& current() const noexcept { return current_; }
    const StaticRingBuffer<StickSample, kTrailCapacity>& trail() const noexcept { return trail_; }
    const DriftAnalyzer& drift() const noexcept { return drift_; }
    const SnapbackDetector& snapback() const noexcept { return snapback_; }
    const CircularityAnalyzer& circularity() const noexcept { return circularity_; }
    const NoiseHeatmap& heatmap() const noexcept { return heatmap_; }

private:
    StickSample current_{};
    StaticRingBuffer<StickSample, kTrailCapacity> trail_{};
    DriftAnalyzer drift_{};
    SnapbackDetector snapback_{};
    CircularityAnalyzer circularity_{};
    NoiseHeatmap heatmap_{};
};

// -----------------------------------------------------------------------------
// Polling / HID Delta & Jitter Analyzer
// -----------------------------------------------------------------------------
enum class PollingStability : uint8_t {
    Unknown = 0,
    Stable,
    Moderate,
    Unstable
};

struct PollingStats {
    uint32_t sample_count = 0;
    uint32_t min_us = 0;
    uint32_t max_us = 0;
    float mean_us = 0.0f;
    float median_us = 0.0f;
    float p95_us = 0.0f;
    float p99_us = 0.0f;
    float jitter_std_us = 0.0f;
    float effective_hz = 0.0f;
    PollingStability stability = PollingStability::Unknown;
};

struct InputSnapshot {
    uint64_t buttons = 0;
    int32_t lx = 0;
    int32_t ly = 0;
    int32_t rx = 0;
    int32_t ry = 0;
    uint32_t gc_l = 0;
    uint32_t gc_r = 0;

    bool operator==(const InputSnapshot& other) const noexcept {
        return buttons == other.buttons &&
               lx == other.lx && ly == other.ly &&
               rx == other.rx && ry == other.ry &&
               gc_l == other.gc_l && gc_r == other.gc_r;
    }
    bool operator!=(const InputSnapshot& other) const noexcept {
        return !(*this == other);
    }
};

class PollingAnalyzer {
public:
    // Gaps above 100ms mean the user paused moving the controller, not a 10Hz poll rate.
    static constexpr uint64_t kMaxActiveHidGapUs = 100000ULL;

    void reset() noexcept;
    void recordSample(uint64_t timestamp_us, const InputSnapshot& snapshot) noexcept;

    PollingStats computeHidStats() const noexcept;
    PollingStats computeLoopStats() const noexcept;

    const StaticRingBuffer<uint32_t, kPollingBufferCapacity>& hidDeltas() const noexcept {
        return hid_deltas_;
    }
    const StaticRingBuffer<uint32_t, kPollingBufferCapacity>& loopDeltas() const noexcept {
        return loop_deltas_;
    }
    uint64_t totalStateChanges() const noexcept { return total_state_changes_; }
    uint64_t totalLoopSamples() const noexcept { return total_loop_samples_; }

private:
    static PollingStats computeStatsFromBuffer(
        const StaticRingBuffer<uint32_t, kPollingBufferCapacity>& buf) noexcept;

    bool has_prev_loop_ = false;
    uint64_t prev_loop_us_ = 0;

    bool has_prev_snapshot_ = false;
    InputSnapshot prev_snapshot_{};
    uint64_t prev_change_us_ = 0;

    uint64_t total_state_changes_ = 0;
    uint64_t total_loop_samples_ = 0;

    StaticRingBuffer<uint32_t, kPollingBufferCapacity> hid_deltas_{};
    StaticRingBuffer<uint32_t, kPollingBufferCapacity> loop_deltas_{};
};

// -----------------------------------------------------------------------------
// Top-level telemetry container (allocated once at startup)
// -----------------------------------------------------------------------------
struct TelemetrySession {
    StickTelemetry left_stick{};
    StickTelemetry right_stick{};
    PollingAnalyzer polling{};
    float deadzone = kDefaultDeadzone;

    void resetAll() noexcept {
        left_stick.resetAll();
        right_stick.resetAll();
        polling.reset();
    }
};

} // namespace inputtest
