#pragma once

#include "telemetry.hpp"

#include <cstddef>
#include <cstdint>

namespace inputtest {

constexpr const char* kDefaultConfigBaseDir = "sdmc:/config/inputtest-pro";

struct StickCalibration {
    float center_offset_x = 0.0f;        // Suggested center offset [-0.25, +0.25]
    float center_offset_y = 0.0f;        // Suggested center offset [-0.25, +0.25]
    float inner_deadzone = 0.08f;        // Safe radial deadzone AFTER center offset
    float uncompensated_deadzone = 0.08f;// Safe radial deadzone WITHOUT center offset
    float outer_scale = 1.0f;            // Scale multiplier [1.0, 1.25] to recover under-reach
    int32_t center_offset_raw_x = 0;
    int32_t center_offset_raw_y = 0;
    int32_t inner_deadzone_raw = 0;
    int32_t uncompensated_deadzone_raw = 0;
    bool drift_measured = false;
    bool circularity_measured = false;
};

struct CalibrationRecommendation {
    StickCalibration left{};
    StickCalibration right{};
};

struct ControllerIdentity {
    char slug[48] = "default_controller";
    char display_name[64] = "Default Controller";
    char layout_tag[32] = "handheld";
    int player_slot = 0; // 0 = Auto/Handheld+P1, 1..8 = P1..P8
    bool handheld = true;
};

struct ExportResult {
    bool ok = false;
    char json_path[320] = {};
    char remap_ini_path[320] = {};
    char active_ini_path[320] = {};
    char backup_path[320] = {};
    char message[160] = {};
};

// Pure math (host-testable): calculates recommended offset, deadzone, and outer scale
StickCalibration computeStickCalibration(
    const DriftReport& drift,
    const CircularityReport& circ,
    float worst_snapback) noexcept;

CalibrationRecommendation computeCalibrationRecommendation(
    const TelemetrySession& session) noexcept;

// Builds safe filesystem slug (lowercase alphanumeric + underscore)
void sanitizeSlug(const char* input, char* out, std::size_t out_size) noexcept;

// Atomic write helper (.tmp + fflush + fsync + safe rename)
bool writeFileAtomic(const char* target_path, const char* content, std::size_t length) noexcept;

// Exports JSON profile + quick remap .ini + active_profile.ini (with atomic backup if existing)
ExportResult exportControllerProfile(
    const char* base_dir,
    const ControllerIdentity& id,
    const TelemetrySession& session,
    uint64_t timestamp_unix) noexcept;

// Creates atomic backup of existing profile and writes clean neutral profile
ExportResult backupAndResetProfile(
    const char* base_dir,
    const ControllerIdentity& id,
    uint64_t timestamp_unix) noexcept;

} // namespace inputtest
