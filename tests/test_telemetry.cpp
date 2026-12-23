#include "profile_exporter.hpp"
#include "rumble_test.hpp"
#include "telemetry.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>

namespace {

int g_failures = 0;

void checkTrue(bool cond, const char* expr, int line) {
    if (!cond) {
        std::fprintf(stderr, "[FAIL] line %d: %s\n", line, expr);
        ++g_failures;
    }
}

void checkNear(float actual, float expected, float tol, const char* label, int line) {
    if (std::fabs(actual - expected) > tol) {
        std::fprintf(stderr, "[FAIL] line %d: %s actual=%.5f expected=%.5f tol=%.5f\n",
                     line, label, actual, expected, tol);
        ++g_failures;
    }
}

#define EXPECT_TRUE(x) checkTrue((x), #x, __LINE__)
#define EXPECT_NEAR(a, e, t) checkNear((a), (e), (t), #a, __LINE__)

void testNormalizationAndTicks() {
    using namespace inputtest;

    EXPECT_NEAR(normalizeStickAxis(0), 0.0f, 1e-6f);
    EXPECT_NEAR(normalizeStickAxis(32767), 1.0f, 1e-6f);
    EXPECT_NEAR(normalizeStickAxis(-32767), -1.0f, 1e-6f);
    // Clamping out-of-range -32768
    EXPECT_NEAR(normalizeStickAxis(-32768), -1.0f, 1e-6f);
    EXPECT_NEAR(normalizeStickAxis(40000), 1.0f, 1e-6f);

    // Switch cntfrq_el0 = 19,200,000 Hz
    EXPECT_TRUE(ticksToUs(19200000ULL, 19200000ULL) == 1000000ULL);
    EXPECT_TRUE(ticksToUs(19200ULL, 19200000ULL) == 1000ULL);
    // Large multi-hour tick delta without overflow
    const uint64_t ten_hours_ticks = 19200000ULL * 36000ULL;
    EXPECT_TRUE(ticksToUs(ten_hours_ticks, 19200000ULL) == 36000000000ULL);
}

void testRingBuffer() {
    using namespace inputtest;
    StaticRingBuffer<int, 4> rb;
    EXPECT_TRUE(rb.empty());
    rb.push(10);
    rb.push(20);
    rb.push(30);
    EXPECT_TRUE(rb.size() == 3);
    EXPECT_TRUE(rb.at_oldest(0) == 10);
    EXPECT_TRUE(rb.latest() == 30);

    rb.push(40);
    rb.push(50); // overwrites 10
    EXPECT_TRUE(rb.size() == 4);
    EXPECT_TRUE(rb.at_oldest(0) == 20);
    EXPECT_TRUE(rb.at_oldest(3) == 50);
    EXPECT_TRUE(rb.latest() == 50);
}

void testDriftDetection() {
    using namespace inputtest;
    StickTelemetry stick;

    // Start 4-second rest drift test
    stick.startDriftTest(0, 4000);
    EXPECT_TRUE(stick.drift().isSampling());

    // Simulate steady drift around (+0.12, -0.05) with small jitter
    for (uint64_t i = 0; i <= 240; ++i) {
        const uint64_t t_us = i * 16667ULL; // ~60 Hz -> reaches 4.0s
        const int32_t jx = (i % 2 == 0) ? 160 : -160;
        const int32_t jy = (i % 3 == 0) ? 100 : -100;
        const int32_t rx = static_cast<int32_t>(0.12f * 32767.0f) + jx;
        const int32_t ry = static_cast<int32_t>(-0.05f * 32767.0f) + jy;
        stick.update(rx, ry, t_us, 0.10f);
    }

    const DriftReport rep = stick.drift().report();
    EXPECT_TRUE(rep.state == DriftState::Completed);
    EXPECT_TRUE(rep.sample_count >= 240);
    EXPECT_NEAR(rep.offset_x, 0.12f, 0.006f);
    EXPECT_NEAR(rep.offset_y, -0.05f, 0.006f);
    EXPECT_TRUE(rep.mean_magnitude > 0.12f);
    EXPECT_TRUE(rep.peak_magnitude >= rep.mean_magnitude);
    EXPECT_TRUE(rep.pct_outside_deadzone > 95.0f);
    EXPECT_TRUE(rep.severity == DriftSeverity::Severe || rep.severity == DriftSeverity::Moderate);
}

void testSnapbackDetection() {
    using namespace inputtest;
    StickTelemetry stick;

    // 1. Hold stick at +100% X
    stick.update(32767, 0, 100000ULL, 0.10f);
    stick.update(32767, 0, 116667ULL, 0.10f);

    // 2. Release rapidly: +60% -> +10% -> -18% -> -24% -> -8% -> +2%
    stick.update(19660, 0, 125000ULL, 0.10f);
    stick.update(3276,  0, 133000ULL, 0.10f);
    stick.update(-5898, 0, 141000ULL, 0.10f); // -18%
    stick.update(-7864, 0, 149000ULL, 0.10f); // -24% peak overshoot
    stick.update(-2621, 0, 157000ULL, 0.10f); // returning
    stick.update(655,   0, 165000ULL, 0.10f); // settled past zero

    EXPECT_TRUE(stick.snapback().totalEvents() == 1);
    EXPECT_TRUE(stick.snapback().hasLastEvent());
    const SnapbackEvent ev = stick.snapback().lastEvent();
    EXPECT_NEAR(ev.peak_deflection, 1.0f, 0.01f);
    EXPECT_NEAR(ev.overshoot_magnitude, 0.24f, 0.01f);
    EXPECT_TRUE(ev.return_time_ms > 15.0f && ev.return_time_ms < 40.0f);
    EXPECT_NEAR(ev.axis_angle_deg, 0.0f, 1.0f);
}

void testCircularity() {
    using namespace inputtest;
    constexpr float kTwoPi = 6.28318530717958647692f;

    // Case 1: Ideal unit circle -> 0% error, 100% coverage
    StickTelemetry perfect;
    for (int i = 0; i < 360; ++i) {
        const float ang = (static_cast<float>(i) / 360.0f) * kTwoPi;
        const int32_t rx = static_cast<int32_t>(std::lround(std::cos(ang) * 32767.0f));
        const int32_t ry = static_cast<int32_t>(std::lround(std::sin(ang) * 32767.0f));
        perfect.update(rx, ry, static_cast<uint64_t>(i) * 8000ULL, 0.10f);
    }
    const CircularityReport r_perf = perfect.circularity().report();
    EXPECT_TRUE(r_perf.sectors_covered == kCircularitySectors);
    EXPECT_NEAR(r_perf.coverage_pct, 100.0f, 0.1f);
    EXPECT_NEAR(r_perf.avg_error_pct, 0.0f, 0.2f);
    EXPECT_NEAR(r_perf.mean_radius, 1.0f, 0.005f);

    // Case 2: Under-reaching circle (radius = 0.85) -> 15% error
    StickTelemetry under;
    for (int i = 0; i < 360; ++i) {
        const float ang = (static_cast<float>(i) / 360.0f) * kTwoPi;
        const int32_t rx = static_cast<int32_t>(std::lround(std::cos(ang) * 0.85f * 32767.0f));
        const int32_t ry = static_cast<int32_t>(std::lround(std::sin(ang) * 0.85f * 32767.0f));
        under.update(rx, ry, static_cast<uint64_t>(i) * 8000ULL, 0.10f);
    }
    const CircularityReport r_under = under.circularity().report();
    EXPECT_NEAR(r_under.avg_error_pct, 15.0f, 0.3f);
    EXPECT_NEAR(r_under.mean_radius, 0.85f, 0.01f);
}

void testPollingPercentiles() {
    using namespace inputtest;
    PollingAnalyzer poller;

    // 100 state changes: 94 at 8000 us (125Hz), 4 at 12000 us, 2 spikes at 24000 us
    uint64_t t = 0;
    InputSnapshot snap{};
    poller.recordSample(t, snap);

    for (int i = 1; i <= 100; ++i) {
        uint64_t dt = 8000ULL;
        if (i >= 95 && i <= 98) dt = 12000ULL;
        if (i >= 99) dt = 24000ULL;
        t += dt;
        snap.lx = i * 100;
        poller.recordSample(t, snap);
    }

    const PollingStats st = poller.computeHidStats();
    EXPECT_TRUE(st.sample_count == 100);
    EXPECT_TRUE(st.min_us == 8000);
    EXPECT_TRUE(st.max_us == 24000);
    EXPECT_NEAR(st.median_us, 8000.0f, 1.0f);
    EXPECT_TRUE(st.p95_us >= 11500.0f && st.p95_us <= 12500.0f);
    EXPECT_TRUE(st.p99_us >= 22000.0f && st.p99_us <= 24000.0f);
    EXPECT_TRUE(st.effective_hz > 100.0f && st.effective_hz < 130.0f);
}

void testRumbleSafetyClampingAndSweep() {
    using namespace inputtest;

    RumbleParams unsafe{};
    unsafe.amp_low = 2.5f;
    unsafe.amp_high = -0.3f;
    unsafe.freq_low = 10.0f;
    unsafe.freq_high = 2000.0f;

    const RumbleParams safe = sanitizeRumbleParams(unsafe);
    EXPECT_NEAR(safe.amp_low, kRumbleMaxAmp, 1e-6f);
    EXPECT_NEAR(safe.amp_high, kRumbleMinAmp, 1e-6f);
    EXPECT_NEAR(safe.freq_low, kRumbleMinFreqLow, 1e-6f);
    EXPECT_NEAR(safe.freq_high, kRumbleMaxFreqHigh, 1e-6f);

    RumbleParams frame{};
    RumbleParams base{};
    base.amp_low = 0.5f;
    base.amp_high = 0.5f;

    // Continuous stops cleanly at 8s thermal cap
    EXPECT_TRUE(evaluateRumblePattern(RumblePattern::Continuous, 1000000ULL, base, frame));
    EXPECT_TRUE(!evaluateRumblePattern(RumblePattern::Continuous, kRumbleMaxContinuousUs, base, frame));
    EXPECT_NEAR(frame.amp_low, 0.0f, 1e-6f);
    EXPECT_NEAR(frame.amp_high, 0.0f, 1e-6f);
}

void testCalibrationAndAtomicExport() {
    using namespace inputtest;
    TelemetrySession session{};

    // Populate left stick with drift + snapback + 0.88 under-reach circularity
    session.left_stick.startDriftTest(0, 1000);
    for (int i = 0; i <= 70; ++i) {
        session.left_stick.update(
            static_cast<int32_t>(0.09f * 32767.0f),
            static_cast<int32_t>(-0.04f * 32767.0f),
            static_cast<uint64_t>(i) * 16000ULL,
            0.10f);
    }

    constexpr float kTwoPi = 6.28318530717958647692f;
    for (int i = 0; i < 360; ++i) {
        const float ang = (static_cast<float>(i) / 360.0f) * kTwoPi;
        const int32_t rx = static_cast<int32_t>(std::lround(std::cos(ang) * 0.88f * 32767.0f));
        const int32_t ry = static_cast<int32_t>(std::lround(std::sin(ang) * 0.88f * 32767.0f));
        session.left_stick.update(rx, ry, 2000000ULL + static_cast<uint64_t>(i) * 8000ULL, 0.10f);
    }

    const CalibrationRecommendation rec = computeCalibrationRecommendation(session);
    EXPECT_TRUE(rec.left.drift_measured);
    EXPECT_TRUE(rec.left.circularity_measured);
    EXPECT_NEAR(rec.left.center_offset_x, 0.09f, 0.005f);
    EXPECT_NEAR(rec.left.center_offset_y, -0.04f, 0.005f);
    EXPECT_TRUE(rec.left.uncompensated_deadzone > rec.left.inner_deadzone);
    EXPECT_NEAR(rec.left.outer_scale, 1.0f / 0.88f, 0.02f);

    // Test atomic export + backup + reset on local temp folder
    ControllerIdentity id{};
    sanitizeSlug("Pro Controller P1!", id.slug, sizeof(id.slug));
    EXPECT_TRUE(std::strcmp(id.slug, "pro_controller_p1") == 0);
    std::snprintf(id.display_name, sizeof(id.display_name), "Pro Controller P1");
    std::snprintf(id.layout_tag, sizeof(id.layout_tag), "pro_fullkey");

    const char* tmp_dir = "build_test_export";
    const ExportResult r1 = exportControllerProfile(tmp_dir, id, session, 1735000000ULL);
    EXPECT_TRUE(r1.ok);

    struct stat st{};
    EXPECT_TRUE(stat(r1.json_path, &st) == 0 && st.st_size > 200);
    EXPECT_TRUE(stat(r1.remap_ini_path, &st) == 0 && st.st_size > 200);
    EXPECT_TRUE(stat(r1.active_ini_path, &st) == 0 && st.st_size > 50);

    // Second export / reset must create backup atomically
    const ExportResult r2 = backupAndResetProfile(tmp_dir, id, 1735000100ULL);
    EXPECT_TRUE(r2.ok);
    EXPECT_TRUE(stat(r2.backup_path, &st) == 0 && st.st_size > 200);
}

} // namespace

int main() {
    testNormalizationAndTicks();
    testRingBuffer();
    testDriftDetection();
    testSnapbackDetection();
    testCircularity();
    testPollingPercentiles();
    testRumbleSafetyClampingAndSweep();
    testCalibrationAndAtomicExport();

    if (g_failures == 0) {
        std::printf("[PASS] All InputTest-Pro host unit tests passed!\n");
        return 0;
    }
    std::fprintf(stderr, "[FAIL] %d test assertion(s) failed.\n", g_failures);
    return 1;
}
