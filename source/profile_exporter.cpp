#include "profile_exporter.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <sys/stat.h>

#if defined(_WIN32)
#include <direct.h>
#include <io.h>
#else
#include <unistd.h>
#endif

namespace inputtest {

namespace {

constexpr float kMaxOffsetCorrection = 0.25f;
constexpr float kMinSafeDeadzone = 0.04f;
constexpr float kSafetyMargin = 0.02f;
constexpr float kMaxOuterScale = 1.25f;

bool fileExists(const char* path) noexcept {
    struct stat st{};
    return (path != nullptr && stat(path, &st) == 0);
}

int makeDirSingle(const char* path) noexcept {
#if defined(_WIN32)
    return _mkdir(path);
#else
    return mkdir(path, 0777);
#endif
}

bool ensureDirectoryRecursive(const char* dir_path) noexcept {
    if (dir_path == nullptr || dir_path[0] == '\0') return false;

    char buf[256];
    std::snprintf(buf, sizeof(buf), "%s", dir_path);
    const std::size_t len = std::strlen(buf);
    if (len == 0) return false;

    // Skip device prefix such as "sdmc:/" or "C:/"
    std::size_t start = 0;
    for (std::size_t i = 0; i < len; ++i) {
        if (buf[i] == ':') {
            start = i + 1;
            if (start < len && (buf[start] == '/' || buf[start] == '\\')) {
                ++start;
            }
            break;
        }
    }

    for (std::size_t i = start; i < len; ++i) {
        if (buf[i] == '/' || buf[i] == '\\') {
            if (i == 0) continue;
            const char saved = buf[i];
            buf[i] = '\0';
            makeDirSingle(buf);
            buf[i] = saved;
        }
    }
    makeDirSingle(buf);
    return fileExists(buf);
}

bool copyFileAtomic(const char* src_path, const char* dst_path) noexcept {
    if (!fileExists(src_path)) return false;

    std::FILE* in = std::fopen(src_path, "rb");
    if (!in) return false;

    std::fseek(in, 0, SEEK_END);
    const long sz = std::ftell(in);
    std::fseek(in, 0, SEEK_SET);
    if (sz < 0 || sz > 65536L) {
        std::fclose(in);
        return false;
    }

    char buffer[65536];
    const std::size_t read_n =
        (sz > 0) ? std::fread(buffer, 1, static_cast<std::size_t>(sz), in) : 0;
    std::fclose(in);

    if (static_cast<long>(read_n) != sz) {
        return false;
    }
    return writeFileAtomic(dst_path, buffer, read_n);
}

const char* severityToString(DriftSeverity sev) noexcept {
    switch (sev) {
        case DriftSeverity::None:     return "NONE";
        case DriftSeverity::Mild:     return "MILD";
        case DriftSeverity::Moderate: return "MODERATE";
        case DriftSeverity::Severe:   return "SEVERE";
    }
    return "NONE";
}

const char* stabilityToString(PollingStability st) noexcept {
    switch (st) {
        case PollingStability::Unknown:  return "UNKNOWN";
        case PollingStability::Stable:   return "STABLE";
        case PollingStability::Moderate: return "MODERATE";
        case PollingStability::Unstable: return "UNSTABLE";
    }
    return "UNKNOWN";
}

} // namespace

StickCalibration computeStickCalibration(
    const DriftReport& drift,
    const CircularityReport& circ,
    float worst_snapback) noexcept {
    StickCalibration cal{};

    const bool has_drift = (drift.sample_count > 0 && drift.state == DriftState::Completed);
    cal.drift_measured = has_drift;

    float residual_noise = 0.02f;
    float uncomp_peak = 0.04f;

    if (has_drift) {
        cal.center_offset_x =
            clampFloat(drift.offset_x, -kMaxOffsetCorrection, kMaxOffsetCorrection);
        cal.center_offset_y =
            clampFloat(drift.offset_y, -kMaxOffsetCorrection, kMaxOffsetCorrection);

        const float residual_peak = std::max(0.0f, drift.peak_magnitude - drift.offset_magnitude);
        const float rms_bound = drift.jitter_rms * 2.5f;
        residual_noise = std::max(residual_peak, rms_bound);
        uncomp_peak = drift.peak_magnitude;
    }

    const float snapback_guard =
        (worst_snapback > 0.0f) ? (worst_snapback + kSafetyMargin) : 0.0f;

    const float inner_dz =
        std::max({kMinSafeDeadzone, residual_noise + kSafetyMargin, snapback_guard});
    const float uncomp_dz =
        std::max({inner_dz, uncomp_peak + kSafetyMargin});

    cal.inner_deadzone = clampFloat(inner_dz, kMinSafeDeadzone, kMaxDeadzone);
    cal.uncompensated_deadzone = clampFloat(uncomp_dz, kMinSafeDeadzone, kMaxDeadzone);

    // Outer scale correction if at least 50% of 360-degree sweep was captured
    if (circ.sectors_covered >= (kCircularitySectors / 2) && circ.mean_radius > 0.50f) {
        cal.circularity_measured = true;
        if (circ.mean_radius < 0.98f) {
            cal.outer_scale = clampFloat(1.0f / circ.mean_radius, 1.0f, kMaxOuterScale);
        } else {
            cal.outer_scale = 1.0f;
        }
    } else {
        cal.circularity_measured = false;
        cal.outer_scale = 1.0f;
    }

    cal.center_offset_raw_x =
        static_cast<int32_t>(std::lround(cal.center_offset_x * static_cast<float>(kStickRawMax)));
    cal.center_offset_raw_y =
        static_cast<int32_t>(std::lround(cal.center_offset_y * static_cast<float>(kStickRawMax)));
    cal.inner_deadzone_raw =
        static_cast<int32_t>(std::lround(cal.inner_deadzone * static_cast<float>(kStickRawMax)));
    cal.uncompensated_deadzone_raw = static_cast<int32_t>(
        std::lround(cal.uncompensated_deadzone * static_cast<float>(kStickRawMax)));

    return cal;
}

CalibrationRecommendation computeCalibrationRecommendation(
    const TelemetrySession& session) noexcept {
    CalibrationRecommendation rec{};
    rec.left = computeStickCalibration(
        session.left_stick.drift().report(),
        session.left_stick.circularity().report(),
        session.left_stick.snapback().worstOvershoot());
    rec.right = computeStickCalibration(
        session.right_stick.drift().report(),
        session.right_stick.circularity().report(),
        session.right_stick.snapback().worstOvershoot());
    return rec;
}

void sanitizeSlug(const char* input, char* out, std::size_t out_size) noexcept {
    if (out == nullptr || out_size == 0) return;
    if (input == nullptr || input[0] == '\0') {
        std::snprintf(out, out_size, "controller");
        return;
    }

    std::size_t w = 0;
    for (std::size_t r = 0; input[r] != '\0' && (w + 1) < out_size; ++r) {
        const unsigned char ch = static_cast<unsigned char>(input[r]);
        if (std::isalnum(ch)) {
            out[w++] = static_cast<char>(std::tolower(ch));
        } else if (ch == '-' || ch == '_' || ch == ' ') {
            if (w > 0 && out[w - 1] != '_') {
                out[w++] = '_';
            }
        }
    }
    while (w > 0 && out[w - 1] == '_') {
        --w;
    }
    if (w == 0) {
        std::snprintf(out, out_size, "controller");
    } else {
        out[w] = '\0';
    }
}

bool writeFileAtomic(const char* target_path, const char* content, std::size_t length) noexcept {
    if (target_path == nullptr || content == nullptr) return false;

    char tmp_path[340];
    char prev_path[340];
    std::snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", target_path);
    std::snprintf(prev_path, sizeof(prev_path), "%s.prev", target_path);

    std::FILE* f = std::fopen(tmp_path, "wb");
    if (!f) {
        return false;
    }

    const std::size_t written = (length > 0) ? std::fwrite(content, 1, length, f) : 0;
    const int flush_rc = std::fflush(f);
#if defined(_WIN32)
    const int sync_rc = _commit(_fileno(f));
#else
    const int sync_rc = fsync(fileno(f));
#endif
    const int close_rc = std::fclose(f);

    if (written != length || flush_rc != 0 || sync_rc != 0 || close_rc != 0) {
        std::remove(tmp_path);
        return false;
    }

    // Fast path: POSIX atomic rename directly replaces target
    if (std::rename(tmp_path, target_path) == 0) {
        return true;
    }

    // FAT32 / Horizon sdmc / Windows path: preserve existing target as .prev until new rename succeeds
    std::remove(prev_path);
    const bool had_target = fileExists(target_path);
    if (had_target && std::rename(target_path, prev_path) != 0) {
        std::remove(tmp_path);
        return false;
    }

    if (std::rename(tmp_path, target_path) != 0) {
        // Roll back original target on failure
        if (had_target) {
            std::rename(prev_path, target_path);
        }
        std::remove(tmp_path);
        return false;
    }

    if (had_target) {
        std::remove(prev_path);
    }
    return true;
}

ExportResult exportControllerProfile(
    const char* base_dir,
    const ControllerIdentity& id,
    const TelemetrySession& session,
    uint64_t timestamp_unix) noexcept {
    ExportResult res{};
    if (base_dir == nullptr || base_dir[0] == '\0') {
        std::snprintf(res.message, sizeof(res.message), "Diretorio base invalido.");
        return res;
    }

    char profiles_dir[200];
    char backups_dir[200];
    std::snprintf(profiles_dir, sizeof(profiles_dir), "%s/profiles", base_dir);
    std::snprintf(backups_dir, sizeof(backups_dir), "%s/backups", base_dir);

    if (!ensureDirectoryRecursive(profiles_dir) || !ensureDirectoryRecursive(backups_dir)) {
        std::snprintf(res.message, sizeof(res.message), "Falha ao criar pastas em %s.", base_dir);
        return res;
    }

    char clean_slug[48];
    sanitizeSlug(id.slug, clean_slug, sizeof(clean_slug));

    std::snprintf(res.json_path, sizeof(res.json_path), "%s/%s.json", profiles_dir, clean_slug);
    std::snprintf(res.remap_ini_path, sizeof(res.remap_ini_path), "%s/%s_remap.ini", profiles_dir, clean_slug);
    std::snprintf(res.active_ini_path, sizeof(res.active_ini_path), "%s/active_profile.ini", base_dir);
    std::snprintf(res.backup_path, sizeof(res.backup_path), "%s/%s_backup.json", backups_dir, clean_slug);

    // Atomic backup of existing JSON profile before overwriting
    if (fileExists(res.json_path)) {
        copyFileAtomic(res.json_path, res.backup_path);
    }

    const DriftReport l_drift = session.left_stick.drift().report();
    const DriftReport r_drift = session.right_stick.drift().report();
    const CircularityReport l_circ = session.left_stick.circularity().report();
    const CircularityReport r_circ = session.right_stick.circularity().report();
    const PollingStats hid_stats = session.polling.computeHidStats();
    const PollingStats loop_stats = session.polling.computeLoopStats();
    const CalibrationRecommendation rec = computeCalibrationRecommendation(session);

    char json_buf[8192];
    const int json_len = std::snprintf(
        json_buf, sizeof(json_buf),
        "{\n"
        "  \"schema\": \"inputtest-pro.profile.v1\",\n"
        "  \"generated_unix\": %llu,\n"
        "  \"controller\": {\n"
        "    \"slug\": \"%s\",\n"
        "    \"display_name\": \"%s\",\n"
        "    \"layout\": \"%s\",\n"
        "    \"player_slot\": %d,\n"
        "    \"handheld\": %s\n"
        "  },\n"
        "  \"measurement_notes\": \"Horizon OS abstracts Bluetooth/USB transport; HID Hz reflects observed software state updates, not oscilloscope hardware latency.\",\n"
        "  \"polling_hid\": {\n"
        "    \"samples\": %u,\n"
        "    \"effective_hz\": %.2f,\n"
        "    \"mean_us\": %.1f,\n"
        "    \"median_us\": %.1f,\n"
        "    \"p95_us\": %.1f,\n"
        "    \"p99_us\": %.1f,\n"
        "    \"min_us\": %u,\n"
        "    \"max_us\": %u,\n"
        "    \"jitter_std_us\": %.1f,\n"
        "    \"stability\": \"%s\",\n"
        "    \"loop_hz\": %.2f\n"
        "  },\n"
        "  \"left_stick\": {\n"
        "    \"drift\": {\n"
        "      \"completed\": %s,\n"
        "      \"severity\": \"%s\",\n"
        "      \"offset_x\": %.5f,\n"
        "      \"offset_y\": %.5f,\n"
        "      \"mean_magnitude\": %.5f,\n"
        "      \"peak_magnitude\": %.5f,\n"
        "      \"jitter_rms\": %.5f,\n"
        "      \"pct_outside_deadzone\": %.2f\n"
        "    },\n"
        "    \"snapback\": {\n"
        "      \"events\": %u,\n"
        "      \"worst_overshoot\": %.5f\n"
        "    },\n"
        "    \"circularity\": {\n"
        "      \"coverage_pct\": %.1f,\n"
        "      \"avg_error_pct\": %.2f,\n"
        "      \"max_error_pct\": %.2f,\n"
        "      \"mean_radius\": %.4f\n"
        "    },\n"
        "    \"recommended_calibration\": {\n"
        "      \"center_offset_x\": %.5f,\n"
        "      \"center_offset_y\": %.5f,\n"
        "      \"center_offset_raw_x\": %d,\n"
        "      \"center_offset_raw_y\": %d,\n"
        "      \"inner_deadzone\": %.4f,\n"
        "      \"inner_deadzone_raw\": %d,\n"
        "      \"uncompensated_deadzone\": %.4f,\n"
        "      \"uncompensated_deadzone_raw\": %d,\n"
        "      \"outer_scale\": %.4f\n"
        "    }\n"
        "  },\n"
        "  \"right_stick\": {\n"
        "    \"drift\": {\n"
        "      \"completed\": %s,\n"
        "      \"severity\": \"%s\",\n"
        "      \"offset_x\": %.5f,\n"
        "      \"offset_y\": %.5f,\n"
        "      \"mean_magnitude\": %.5f,\n"
        "      \"peak_magnitude\": %.5f,\n"
        "      \"jitter_rms\": %.5f,\n"
        "      \"pct_outside_deadzone\": %.2f\n"
        "    },\n"
        "    \"snapback\": {\n"
        "      \"events\": %u,\n"
        "      \"worst_overshoot\": %.5f\n"
        "    },\n"
        "    \"circularity\": {\n"
        "      \"coverage_pct\": %.1f,\n"
        "      \"avg_error_pct\": %.2f,\n"
        "      \"max_error_pct\": %.2f,\n"
        "      \"mean_radius\": %.4f\n"
        "    },\n"
        "    \"recommended_calibration\": {\n"
        "      \"center_offset_x\": %.5f,\n"
        "      \"center_offset_y\": %.5f,\n"
        "      \"center_offset_raw_x\": %d,\n"
        "      \"center_offset_raw_y\": %d,\n"
        "      \"inner_deadzone\": %.4f,\n"
        "      \"inner_deadzone_raw\": %d,\n"
        "      \"uncompensated_deadzone\": %.4f,\n"
        "      \"uncompensated_deadzone_raw\": %d,\n"
        "      \"outer_scale\": %.4f\n"
        "    }\n"
        "  }\n"
        "}\n",
        static_cast<unsigned long long>(timestamp_unix),
        clean_slug, id.display_name, id.layout_tag, id.player_slot,
        id.handheld ? "true" : "false",
        hid_stats.sample_count, hid_stats.effective_hz, hid_stats.mean_us,
        hid_stats.median_us, hid_stats.p95_us, hid_stats.p99_us,
        hid_stats.min_us, hid_stats.max_us, hid_stats.jitter_std_us,
        stabilityToString(hid_stats.stability), loop_stats.effective_hz,
        // Left stick
        l_drift.state == DriftState::Completed ? "true" : "false",
        severityToString(l_drift.severity),
        l_drift.offset_x, l_drift.offset_y, l_drift.mean_magnitude,
        l_drift.peak_magnitude, l_drift.jitter_rms, l_drift.pct_outside_deadzone,
        session.left_stick.snapback().totalEvents(),
        session.left_stick.snapback().worstOvershoot(),
        l_circ.coverage_pct, l_circ.avg_error_pct, l_circ.max_error_pct, l_circ.mean_radius,
        rec.left.center_offset_x, rec.left.center_offset_y,
        rec.left.center_offset_raw_x, rec.left.center_offset_raw_y,
        rec.left.inner_deadzone, rec.left.inner_deadzone_raw,
        rec.left.uncompensated_deadzone, rec.left.uncompensated_deadzone_raw,
        rec.left.outer_scale,
        // Right stick
        r_drift.state == DriftState::Completed ? "true" : "false",
        severityToString(r_drift.severity),
        r_drift.offset_x, r_drift.offset_y, r_drift.mean_magnitude,
        r_drift.peak_magnitude, r_drift.jitter_rms, r_drift.pct_outside_deadzone,
        session.right_stick.snapback().totalEvents(),
        session.right_stick.snapback().worstOvershoot(),
        r_circ.coverage_pct, r_circ.avg_error_pct, r_circ.max_error_pct, r_circ.mean_radius,
        rec.right.center_offset_x, rec.right.center_offset_y,
        rec.right.center_offset_raw_x, rec.right.center_offset_raw_y,
        rec.right.inner_deadzone, rec.right.inner_deadzone_raw,
        rec.right.uncompensated_deadzone, rec.right.uncompensated_deadzone_raw,
        rec.right.outer_scale);

    if (json_len <= 0 || static_cast<std::size_t>(json_len) >= sizeof(json_buf)) {
        std::snprintf(res.message, sizeof(res.message), "Erro ao formatar JSON do perfil.");
        return res;
    }

    char remap_buf[4096];
    const int remap_len = std::snprintf(
        remap_buf, sizeof(remap_buf),
        "; ============================================================================\n"
        "; InputTest-Pro - Configuracao Rapida de Calibracao / Remapeamento\n"
        "; ============================================================================\n"
        "; AVISO IMPORTANTE:\n"
        ";   Este arquivo fornece valores calculados prontos para referencia/importacao.\n"
        ";   O schema exato de plugins da comunidade (como sys-con, Mission Control ou\n"
        ";   camadas de remapeamento) varia conforme a versao instalada.\n"
        ";   SEMPRE confira a documentacao/schema da sua versao antes de copiar chaves!\n"
        "; ============================================================================\n"
        "\n"
        "[metadata]\n"
        "controller = %s\n"
        "layout = %s\n"
        "generated_unix = %llu\n"
        "source_profile_json = %s\n"
        "\n"
        "[stick_left]\n"
        "; Offset de centro para subtrair da leitura bruta (normalizado -1..1 e raw -32767..32767)\n"
        "center_offset_x = %.5f\n"
        "center_offset_y = %.5f\n"
        "center_offset_raw_x = %d\n"
        "center_offset_raw_y = %d\n"
        "; Deadzone radial segura COM compensacao de centro\n"
        "deadzone_compensated = %.4f\n"
        "deadzone_compensated_pct = %.1f\n"
        "; Deadzone radial segura SEM compensacao de centro (ex.: plugins so com deadzone)\n"
        "deadzone_uncompensated = %.4f\n"
        "deadzone_uncompensated_pct = %.1f\n"
        "; Fator de escala para compensar sub-alcance na borda externa\n"
        "outer_scale = %.4f\n"
        "\n"
        "[stick_right]\n"
        "center_offset_x = %.5f\n"
        "center_offset_y = %.5f\n"
        "center_offset_raw_x = %d\n"
        "center_offset_raw_y = %d\n"
        "deadzone_compensated = %.4f\n"
        "deadzone_compensated_pct = %.1f\n"
        "deadzone_uncompensated = %.4f\n"
        "deadzone_uncompensated_pct = %.1f\n"
        "outer_scale = %.4f\n"
        "\n"
        "; --- Exemplo de referencia (conferir schema da versao instalada do sys-con) ---\n"
        "[suggested_sys_con_reference]\n"
        "; Em sys-con (config/sys-con/config_global.ini ou por VID/PID), a deadzone\n"
        "; costuma ser expressa em porcentagem inteira (0..100). Verifique sua versao!\n"
        "analog_deadzone_left_pct = %d\n"
        "analog_deadzone_right_pct = %d\n"
        "\n"
        "; --- Notas para Mission Control ---\n"
        "[suggested_mission_control_notes]\n"
        "; Mission Control usa calibracao de fabrica/usuario em /config/MissionControl/controllers/\n"
        "; Utilize center_offset_raw e deadzone_uncompensated acima apenas como guia apos\n"
        "; validar o formato suportado pela versao instalada do Mission Control.\n",
        id.display_name, id.layout_tag,
        static_cast<unsigned long long>(timestamp_unix), res.json_path,
        rec.left.center_offset_x, rec.left.center_offset_y,
        rec.left.center_offset_raw_x, rec.left.center_offset_raw_y,
        rec.left.inner_deadzone, rec.left.inner_deadzone * 100.0f,
        rec.left.uncompensated_deadzone, rec.left.uncompensated_deadzone * 100.0f,
        rec.left.outer_scale,
        rec.right.center_offset_x, rec.right.center_offset_y,
        rec.right.center_offset_raw_x, rec.right.center_offset_raw_y,
        rec.right.inner_deadzone, rec.right.inner_deadzone * 100.0f,
        rec.right.uncompensated_deadzone, rec.right.uncompensated_deadzone * 100.0f,
        rec.right.outer_scale,
        static_cast<int>(std::ceil(rec.left.uncompensated_deadzone * 100.0f)),
        static_cast<int>(std::ceil(rec.right.uncompensated_deadzone * 100.0f)));

    if (remap_len <= 0 || static_cast<std::size_t>(remap_len) >= sizeof(remap_buf)) {
        std::snprintf(res.message, sizeof(res.message), "Erro ao formatar .ini de remapeamento.");
        return res;
    }

    // Compact summary consumed by the optional libtesla companion overlay (.ovl)
    char active_buf[1024];
    const int active_len = std::snprintf(
        active_buf, sizeof(active_buf),
        "controller=%s\n"
        "layout=%s\n"
        "left_deadzone=%.4f\n"
        "left_offset_x=%.5f\n"
        "left_offset_y=%.5f\n"
        "left_drift=%s\n"
        "left_circ_err=%.2f\n"
        "right_deadzone=%.4f\n"
        "right_offset_x=%.5f\n"
        "right_offset_y=%.5f\n"
        "right_drift=%s\n"
        "right_circ_err=%.2f\n"
        "hid_hz=%.1f\n",
        id.display_name, id.layout_tag,
        rec.left.uncompensated_deadzone, rec.left.center_offset_x, rec.left.center_offset_y,
        severityToString(l_drift.severity), l_circ.avg_error_pct,
        rec.right.uncompensated_deadzone, rec.right.center_offset_x, rec.right.center_offset_y,
        severityToString(r_drift.severity), r_circ.avg_error_pct,
        hid_stats.effective_hz);

    if (active_len <= 0 || static_cast<std::size_t>(active_len) >= sizeof(active_buf)) {
        std::snprintf(res.message, sizeof(res.message), "Erro ao formatar active_profile.ini.");
        return res;
    }

    if (!writeFileAtomic(res.json_path, json_buf, static_cast<std::size_t>(json_len))) {
        std::snprintf(res.message, sizeof(res.message), "Erro de escrita atomica no JSON.");
        return res;
    }
    if (!writeFileAtomic(res.remap_ini_path, remap_buf, static_cast<std::size_t>(remap_len))) {
        std::snprintf(res.message, sizeof(res.message), "Erro de escrita atomica no remap .ini.");
        return res;
    }
    if (!writeFileAtomic(res.active_ini_path, active_buf, static_cast<std::size_t>(active_len))) {
        std::snprintf(res.message, sizeof(res.message), "Erro de escrita atomica no active_profile.ini.");
        return res;
    }

    res.ok = true;
    std::snprintf(res.message, sizeof(res.message),
                  "Exportado: %s.json + _remap.ini (backup ok).", clean_slug);
    return res;
}

ExportResult backupAndResetProfile(
    const char* base_dir,
    const ControllerIdentity& id,
    uint64_t timestamp_unix) noexcept {
    TelemetrySession neutral{};
    neutral.deadzone = kDefaultDeadzone;

    ExportResult res = exportControllerProfile(base_dir, id, neutral, timestamp_unix);
    if (res.ok) {
        std::snprintf(res.message, sizeof(res.message),
                      "Backup salvo e perfil '%s' resetado para padrao.", id.slug);
    }
    return res;
}

} // namespace inputtest
