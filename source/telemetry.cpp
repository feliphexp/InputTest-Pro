#include "telemetry.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace inputtest {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 2.0f * kPi;
constexpr float kRadToDeg = 180.0f / kPi;

} // namespace

float clampFloat(float value, float min_v, float max_v) noexcept {
    if (value < min_v) return min_v;
    if (value > max_v) return max_v;
    return value;
}

float normalizeStickAxis(int32_t raw) noexcept {
    if (raw > kStickRawMax) raw = kStickRawMax;
    if (raw < -kStickRawMax) raw = -kStickRawMax;
    return static_cast<float>(raw) / static_cast<float>(kStickRawMax);
}

uint64_t ticksToUs(uint64_t delta_ticks, uint64_t tick_freq_hz) noexcept {
    if (tick_freq_hz == 0) return 0;
    const uint64_t whole_sec = delta_ticks / tick_freq_hz;
    const uint64_t rem_ticks = delta_ticks % tick_freq_hz;
    return whole_sec * 1000000ULL + (rem_ticks * 1000000ULL) / tick_freq_hz;
}

// =============================================================================
// DriftAnalyzer
// =============================================================================
void DriftAnalyzer::reset() noexcept {
    state_ = DriftState::Idle;
    start_us_ = 0;
    last_us_ = 0;
    target_ms_ = 4000;
    sample_count_ = 0;
    outside_dz_count_ = 0;
    sum_x_ = 0.0;
    sum_y_ = 0.0;
    sum_x2_ = 0.0;
    sum_y2_ = 0.0;
    sum_mag_ = 0.0;
    peak_mag_ = 0.0f;
}

void DriftAnalyzer::start(uint64_t now_us, uint32_t duration_ms) noexcept {
    reset();
    state_ = DriftState::Sampling;
    start_us_ = now_us;
    last_us_ = now_us;
    target_ms_ = (duration_ms < 500) ? 500 : duration_ms;
}

void DriftAnalyzer::update(const StickSample& sample, float deadzone) noexcept {
    if (state_ != DriftState::Sampling) {
        return;
    }

    last_us_ = sample.timestamp_us;
    const double dx = static_cast<double>(sample.x);
    const double dy = static_cast<double>(sample.y);

    ++sample_count_;
    sum_x_ += dx;
    sum_y_ += dy;
    sum_x2_ += dx * dx;
    sum_y2_ += dy * dy;
    sum_mag_ += static_cast<double>(sample.magnitude);

    if (sample.magnitude > peak_mag_) {
        peak_mag_ = sample.magnitude;
    }
    if (sample.magnitude > deadzone) {
        ++outside_dz_count_;
    }

    const uint64_t elapsed_us = (sample.timestamp_us >= start_us_)
                                    ? (sample.timestamp_us - start_us_)
                                    : 0ULL;
    if (elapsed_us >= static_cast<uint64_t>(target_ms_) * 1000ULL) {
        state_ = DriftState::Completed;
    }
}

DriftReport DriftAnalyzer::report() const noexcept {
    DriftReport r{};
    r.state = state_;
    r.sample_count = sample_count_;
    r.target_ms = target_ms_;

    if (last_us_ >= start_us_ && state_ != DriftState::Idle) {
        const uint64_t ms = (last_us_ - start_us_) / 1000ULL;
        r.elapsed_ms = (ms > target_ms_) ? target_ms_ : static_cast<uint32_t>(ms);
    }

    if (sample_count_ == 0) {
        return r;
    }

    const double n = static_cast<double>(sample_count_);
    const double mean_x = sum_x_ / n;
    const double mean_y = sum_y_ / n;
    const double var_x = std::max(0.0, (sum_x2_ / n) - (mean_x * mean_x));
    const double var_y = std::max(0.0, (sum_y2_ / n) - (mean_y * mean_y));

    r.offset_x = static_cast<float>(mean_x);
    r.offset_y = static_cast<float>(mean_y);
    r.offset_magnitude = std::sqrt(r.offset_x * r.offset_x + r.offset_y * r.offset_y);
    r.mean_magnitude = static_cast<float>(sum_mag_ / n);
    r.peak_magnitude = peak_mag_;
    r.jitter_rms = static_cast<float>(std::sqrt(var_x + var_y));
    r.pct_outside_deadzone =
        static_cast<float>(outside_dz_count_) * 100.0f / static_cast<float>(sample_count_);

    if (r.peak_magnitude >= 0.18f || r.pct_outside_deadzone >= 50.0f) {
        r.severity = DriftSeverity::Severe;
    } else if (r.peak_magnitude >= 0.10f || r.pct_outside_deadzone >= 15.0f) {
        r.severity = DriftSeverity::Moderate;
    } else if (r.peak_magnitude >= 0.04f || r.pct_outside_deadzone > 0.0f) {
        r.severity = DriftSeverity::Mild;
    } else {
        r.severity = DriftSeverity::None;
    }

    return r;
}

// =============================================================================
// SnapbackDetector
// =============================================================================
void SnapbackDetector::reset() noexcept {
    phase_ = Phase::Idle;
    peak_mag_ = 0.0f;
    dir_x_ = 0.0f;
    dir_y_ = 0.0f;
    axis_angle_deg_ = 0.0f;
    release_start_us_ = 0;
    zero_cross_us_ = 0;
    cur_overshoot_ = 0.0f;
    cur_overshoot_x_ = 0.0f;
    cur_overshoot_y_ = 0.0f;
    cur_overshoot_peak_us_ = 0;
    total_events_ = 0;
    worst_overshoot_ = 0.0f;
    history_.clear();
}

void SnapbackDetector::finalizeOvershoot(uint64_t now_us) noexcept {
    if (cur_overshoot_ >= kMinReportableOvershoot) {
        SnapbackEvent ev{};
        ev.peak_deflection = peak_mag_;
        ev.overshoot_magnitude = cur_overshoot_;
        const uint64_t peak_t = (cur_overshoot_peak_us_ >= release_start_us_)
                                    ? (cur_overshoot_peak_us_ - release_start_us_)
                                    : 0ULL;
        ev.return_time_ms = static_cast<float>(peak_t) / 1000.0f;
        ev.axis_angle_deg = axis_angle_deg_;
        ev.overshoot_x = cur_overshoot_x_;
        ev.overshoot_y = cur_overshoot_y_;
        ev.timestamp_us = now_us;

        history_.push(ev);
        ++total_events_;
        if (cur_overshoot_ > worst_overshoot_) {
            worst_overshoot_ = cur_overshoot_;
        }
    }

    phase_ = Phase::Idle;
    peak_mag_ = 0.0f;
    cur_overshoot_ = 0.0f;
}

void SnapbackDetector::update(const StickSample& sample) noexcept {
    const float mag = sample.magnitude;

    switch (phase_) {
        case Phase::Idle: {
            if (mag >= kArmThreshold) {
                phase_ = Phase::Armed;
                peak_mag_ = mag;
                dir_x_ = sample.x / mag;
                dir_y_ = sample.y / mag;
                axis_angle_deg_ = sample.angle_rad * kRadToDeg;
                if (axis_angle_deg_ < 0.0f) axis_angle_deg_ += 360.0f;
            }
            break;
        }

        case Phase::Armed: {
            if (mag >= kArmThreshold) {
                // Keep tracking the latest high-deflection direction before release
                if (mag >= peak_mag_) {
                    peak_mag_ = mag;
                }
                dir_x_ = sample.x / mag;
                dir_y_ = sample.y / mag;
                axis_angle_deg_ = sample.angle_rad * kRadToDeg;
                if (axis_angle_deg_ < 0.0f) axis_angle_deg_ += 360.0f;
            } else {
                const float proj = sample.x * dir_x_ + sample.y * dir_y_;
                if (proj < kReleaseThreshold) {
                    phase_ = Phase::Returning;
                    release_start_us_ = sample.timestamp_us;

                    // Handle instantaneous jump across zero in a single frame
                    if (proj < 0.0f) {
                        phase_ = Phase::MeasuringOvershoot;
                        zero_cross_us_ = sample.timestamp_us;
                        cur_overshoot_ = -proj;
                        cur_overshoot_x_ = sample.x;
                        cur_overshoot_y_ = sample.y;
                        cur_overshoot_peak_us_ = sample.timestamp_us;
                    }
                }
            }
            break;
        }

        case Phase::Returning: {
            const float proj = sample.x * dir_x_ + sample.y * dir_y_;
            const uint64_t elapsed_us = (sample.timestamp_us >= release_start_us_)
                                            ? (sample.timestamp_us - release_start_us_)
                                            : 0ULL;

            if (mag >= kArmThreshold && proj >= kReleaseThreshold) {
                // User pushed back out before returning to zero
                phase_ = Phase::Armed;
                peak_mag_ = mag;
                dir_x_ = sample.x / mag;
                dir_y_ = sample.y / mag;
                break;
            }

            if (proj < 0.0f) {
                phase_ = Phase::MeasuringOvershoot;
                zero_cross_us_ = sample.timestamp_us;
                cur_overshoot_ = -proj;
                cur_overshoot_x_ = sample.x;
                cur_overshoot_y_ = sample.y;
                cur_overshoot_peak_us_ = sample.timestamp_us;
            } else if (elapsed_us > kMaxReturnWindowUs) {
                // Slow manual release, not a snapback flick
                phase_ = Phase::Idle;
                peak_mag_ = 0.0f;
            }
            break;
        }

        case Phase::MeasuringOvershoot: {
            const float proj = sample.x * dir_x_ + sample.y * dir_y_;
            const uint64_t since_cross_us = (sample.timestamp_us >= zero_cross_us_)
                                                ? (sample.timestamp_us - zero_cross_us_)
                                                : 0ULL;

            if (proj < 0.0f) {
                const float opp = -proj;
                if (opp > cur_overshoot_) {
                    cur_overshoot_ = opp;
                    cur_overshoot_x_ = sample.x;
                    cur_overshoot_y_ = sample.y;
                    cur_overshoot_peak_us_ = sample.timestamp_us;
                }
            }

            // If user actively flicked all the way in the opposite direction manually,
            // or the overshoot window elapsed, or stick rebounded back past zero/settled
            const bool settled_back = (proj >= 0.0f && cur_overshoot_ >= kMinReportableOvershoot);
            const bool window_done = (since_cross_us >= kOvershootWindowUs);

            if (settled_back || window_done) {
                finalizeOvershoot(sample.timestamp_us);
                // Re-arm immediately if already held near opposite extreme
                if (mag >= kArmThreshold) {
                    phase_ = Phase::Armed;
                    peak_mag_ = mag;
                    dir_x_ = sample.x / mag;
                    dir_y_ = sample.y / mag;
                    axis_angle_deg_ = sample.angle_rad * kRadToDeg;
                    if (axis_angle_deg_ < 0.0f) axis_angle_deg_ += 360.0f;
                }
            }
            break;
        }
    }
}

// =============================================================================
// CircularityAnalyzer
// =============================================================================
void CircularityAnalyzer::reset() noexcept {
    sector_max_.fill(0.0f);
}

void CircularityAnalyzer::update(const StickSample& sample) noexcept {
    if (sample.magnitude < kEngageMinRadius) {
        return;
    }

    float angle = sample.angle_rad;
    if (angle < 0.0f) {
        angle += kTwoPi;
    }
    const float sector_f = (angle / kTwoPi) * static_cast<float>(kCircularitySectors);
    std::size_t idx = static_cast<std::size_t>(sector_f) % kCircularitySectors;

    if (sample.magnitude > sector_max_[idx]) {
        sector_max_[idx] = sample.magnitude;
    }
}

CircularityReport CircularityAnalyzer::report() const noexcept {
    CircularityReport r{};
    r.total_sectors = static_cast<uint32_t>(kCircularitySectors);

    double sum_abs_err = 0.0;
    double sum_rad = 0.0;
    double sum_over = 0.0;
    double sum_under = 0.0;
    float max_err = 0.0f;
    float min_rad = std::numeric_limits<float>::max();
    float max_rad = 0.0f;
    uint32_t covered = 0;

    for (float rad : sector_max_) {
        if (rad <= 0.0f) continue;
        ++covered;
        sum_rad += static_cast<double>(rad);
        if (rad < min_rad) min_rad = rad;
        if (rad > max_rad) max_rad = rad;

        const float diff = rad - 1.0f;
        const float abs_err = std::fabs(diff);
        sum_abs_err += static_cast<double>(abs_err);
        if (abs_err > max_err) max_err = abs_err;
        if (diff > 0.0f) {
            sum_over += static_cast<double>(diff);
        } else {
            sum_under += static_cast<double>(-diff);
        }
    }

    r.sectors_covered = covered;
    r.coverage_pct =
        static_cast<float>(covered) * 100.0f / static_cast<float>(kCircularitySectors);

    if (covered > 0) {
        const double dcov = static_cast<double>(covered);
        r.avg_error_pct = static_cast<float>((sum_abs_err / dcov) * 100.0);
        r.max_error_pct = max_err * 100.0f;
        r.mean_radius = static_cast<float>(sum_rad / dcov);
        r.min_radius = min_rad;
        r.max_radius = max_rad;
        r.avg_overshoot_pct = static_cast<float>((sum_over / dcov) * 100.0);
        r.avg_undershoot_pct = static_cast<float>((sum_under / dcov) * 100.0);
    }

    return r;
}

// =============================================================================
// NoiseHeatmap
// =============================================================================
void NoiseHeatmap::reset() noexcept {
    grid_.fill(0);
    max_hits_ = 0;
}

void NoiseHeatmap::update(const StickSample& sample) noexcept {
    if (std::fabs(sample.x) > kCenterRange || std::fabs(sample.y) > kCenterRange) {
        return;
    }

    const float nx = (sample.x + kCenterRange) / (2.0f * kCenterRange); // [0, 1]
    const float ny = (kCenterRange - sample.y) / (2.0f * kCenterRange); // [0, 1], +Y up -> top

    int gx = static_cast<int>(nx * static_cast<float>(kHeatmapGridSize));
    int gy = static_cast<int>(ny * static_cast<float>(kHeatmapGridSize));
    if (gx < 0) gx = 0;
    if (gy < 0) gy = 0;
    if (gx >= static_cast<int>(kHeatmapGridSize)) gx = static_cast<int>(kHeatmapGridSize) - 1;
    if (gy >= static_cast<int>(kHeatmapGridSize)) gy = static_cast<int>(kHeatmapGridSize) - 1;

    uint16_t& cell_ref = grid_[static_cast<std::size_t>(gy) * kHeatmapGridSize +
                               static_cast<std::size_t>(gx)];
    if (cell_ref < std::numeric_limits<uint16_t>::max()) {
        ++cell_ref;
        if (cell_ref > max_hits_) {
            max_hits_ = cell_ref;
        }
    }
}

// =============================================================================
// StickTelemetry
// =============================================================================
void StickTelemetry::resetAll() noexcept {
    current_ = StickSample{};
    trail_.clear();
    drift_.reset();
    snapback_.reset();
    circularity_.reset();
    heatmap_.reset();
}

void StickTelemetry::update(
    int32_t raw_x, int32_t raw_y, uint64_t timestamp_us, float deadzone) noexcept {
    StickSample s{};
    s.raw_x = raw_x;
    s.raw_y = raw_y;
    s.x = normalizeStickAxis(raw_x);
    s.y = normalizeStickAxis(raw_y);
    s.magnitude = std::sqrt(s.x * s.x + s.y * s.y);
    s.angle_rad = std::atan2(s.y, s.x);
    s.timestamp_us = timestamp_us;

    current_ = s;
    trail_.push(s);
    drift_.update(s, deadzone);
    snapback_.update(s);
    circularity_.update(s);
    heatmap_.update(s);
}

// =============================================================================
// PollingAnalyzer
// =============================================================================
void PollingAnalyzer::reset() noexcept {
    has_prev_loop_ = false;
    prev_loop_us_ = 0;
    has_prev_snapshot_ = false;
    prev_snapshot_ = InputSnapshot{};
    prev_change_us_ = 0;
    total_state_changes_ = 0;
    total_loop_samples_ = 0;
    hid_deltas_.clear();
    loop_deltas_.clear();
}

void PollingAnalyzer::recordSample(
    uint64_t timestamp_us, const InputSnapshot& snapshot) noexcept {
    ++total_loop_samples_;

    if (has_prev_loop_ && timestamp_us > prev_loop_us_) {
        const uint64_t dt = timestamp_us - prev_loop_us_;
        if (dt <= 500000ULL) { // ignore long sleep/applet suspension gaps > 500ms
            loop_deltas_.push(static_cast<uint32_t>(dt));
        }
    }
    prev_loop_us_ = timestamp_us;
    has_prev_loop_ = true;

    if (!has_prev_snapshot_) {
        prev_snapshot_ = snapshot;
        prev_change_us_ = timestamp_us;
        has_prev_snapshot_ = true;
        return;
    }

    if (snapshot != prev_snapshot_) {
        ++total_state_changes_;
        if (timestamp_us > prev_change_us_) {
            const uint64_t dt = timestamp_us - prev_change_us_;
            if (dt <= kMaxActiveHidGapUs) {
                hid_deltas_.push(static_cast<uint32_t>(dt));
            }
        }
        prev_snapshot_ = snapshot;
        prev_change_us_ = timestamp_us;
    }
}

PollingStats PollingAnalyzer::computeStatsFromBuffer(
    const StaticRingBuffer<uint32_t, kPollingBufferCapacity>& buf) noexcept {
    PollingStats stats{};
    const std::size_t n = buf.size();
    if (n == 0) {
        return stats;
    }

    // Fixed stack scratch buffer — zero heap allocations
    std::array<uint32_t, kPollingBufferCapacity> sorted{};
    double sum = 0.0;
    uint32_t min_v = std::numeric_limits<uint32_t>::max();
    uint32_t max_v = 0;

    for (std::size_t i = 0; i < n; ++i) {
        const uint32_t v = buf.at_oldest(i);
        sorted[i] = v;
        sum += static_cast<double>(v);
        if (v < min_v) min_v = v;
        if (v > max_v) max_v = v;
    }

    std::sort(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(n));

    const double mean = sum / static_cast<double>(n);
    double var_sum = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        const double diff = static_cast<double>(sorted[i]) - mean;
        var_sum += diff * diff;
    }

    auto percentile = [&](double p) noexcept -> float {
        if (n == 1) return static_cast<float>(sorted[0]);
        const double pos = p * static_cast<double>(n - 1);
        const std::size_t lo = static_cast<std::size_t>(pos);
        const std::size_t hi = (lo + 1 < n) ? (lo + 1) : lo;
        const double frac = pos - static_cast<double>(lo);
        return static_cast<float>(
            static_cast<double>(sorted[lo]) * (1.0 - frac) +
            static_cast<double>(sorted[hi]) * frac);
    };

    stats.sample_count = static_cast<uint32_t>(n);
    stats.min_us = min_v;
    stats.max_us = max_v;
    stats.mean_us = static_cast<float>(mean);
    stats.median_us = percentile(0.50);
    stats.p95_us = percentile(0.95);
    stats.p99_us = percentile(0.99);
    stats.jitter_std_us = static_cast<float>(std::sqrt(var_sum / static_cast<double>(n)));
    stats.effective_hz = (mean > 1.0) ? static_cast<float>(1000000.0 / mean) : 0.0f;

    if (n < 16) {
        stats.stability = PollingStability::Unknown;
    } else {
        const float ratio = (stats.median_us > 1.0f)
                                ? (stats.p99_us / stats.median_us)
                                : 10.0f;
        if (stats.jitter_std_us <= 2000.0f && ratio <= 1.35f) {
            stats.stability = PollingStability::Stable;
        } else if (stats.jitter_std_us <= 6000.0f && ratio <= 2.10f) {
            stats.stability = PollingStability::Moderate;
        } else {
            stats.stability = PollingStability::Unstable;
        }
    }

    return stats;
}

PollingStats PollingAnalyzer::computeHidStats() const noexcept {
    return computeStatsFromBuffer(hid_deltas_);
}

PollingStats PollingAnalyzer::computeLoopStats() const noexcept {
    return computeStatsFromBuffer(loop_deltas_);
}

} // namespace inputtest
