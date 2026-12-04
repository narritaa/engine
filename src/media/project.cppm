export module media.project;

import std;
import core.text;
import core.system;

export struct EngineDefaults {
    // 1. Video / FPS / Filters
    int fps = 30;
    std::string scale_flags_low = "fast_bilinear";
    std::string scale_flags_high = "lanczos";
    std::string unsharp_filter = "unsharp=5:5:0.4:3:3:0.0";
    double speed_blur_threshold = 2.5;
    std::string speed_blur_filter = "tblend=all_mode=average";

    // 2. Gimbal & vidstab
    int gimbal_radius = 55;
    double gimbal_shift = 170.0;
    double gimbal_angle = 0.08;
    double gimbal_strength = 1.0;
    double gimbal_zoom = 14.0;
    int vidstab_shakiness = 10;
    int vidstab_accuracy = 15;
    int vidstab_stepsize = 6;
    std::string vidstab_interpol = "bicubic";
    std::string vidstab_crop = "black";
    double motion_margin = 0.8;
    double motion_pad = 1.0;

    // 3. Encode profiles & resources
    std::string default_resolution = "360p";
    std::string low_codec = "x264";
    std::string low_preset = "ultrafast";
    int low_crf = 30;
    std::string low_audio_bitrate = "96k";
    bool low_stabilize = false;
    std::string mid_codec = "x264";
    std::string mid_preset = "ultrafast";
    int mid_crf = 24;
    std::string mid_audio_bitrate = "128k";
    bool mid_stabilize = true;
    std::string high_codec = "qsv";
    std::string high_preset = "medium";
    int high_crf = 19;
    std::string high_audio_bitrate = "192k";
    bool high_stabilize = true;
    bool high_loudnorm = true;
    double qsv_final_mbps = 12.0;
    double qsv_intermediate_mbps = 22.0;
    int qsv_final_max_mbps = 28;
    int qsv_intermediate_max_mbps = 45;
    int intermediate_crf_delta = 4;
    int intermediate_crf_min = 14;
    int workers_x264 = 4;
    int workers_qsv = 2;
    int threads_card = 2;
    int threads_clip = 3;
    int threads_detect = 4;
    int threads_final = 6;

    // 4. Audio DSP & Loudnorm
    std::string audio_polish_filter =
        "highpass=f=85,afftdn=nr=10:nf=-28,acompressor=threshold=-20dB:ratio=3:attack=10:release=150:makeup=2.5dB";
    double audio_fast_speed_threshold = 1.5;
    double audio_fast_gain_db = -24.0;
    double loudnorm_i = -14.0;
    double loudnorm_tp = -1.5;
    double loudnorm_lra = 9.0;
    double audio_duck_db = -11.5;
    double audio_threshold_db = -34.0;
    double audio_attack_ms = 50.0;
    double audio_release_ms = 340.0;
    double audio_ceiling_db = -1.0;
    double audio_rms_ms = 30.0;
    double audio_lookahead_ms = 25.0;

    // 5. Layout & ASS style
    std::string journal_bg = "#181B19";
    std::string journal_border = "#D8D1C2";
    int journal_frame_h = 980;
    int journal_pos_x = 180;
    std::string blur_border = "#2E3238";
    int blur_frame_w = 760;
    std::string blur_bg_filter = "boxblur=4:2,eq=brightness=-0.22:saturation=0.45:contrast=0.88";
    std::string font_name = "Segoe UI";
    int sub_size_landscape = 44;
    int sub_size_portrait = 40;
    double sub_y_landscape = 91.0;
    double sub_y_portrait = 80.0;
    int note_size = 36;
    std::string note_color = "#F2ECD9";
    int clock_size_landscape = 36;
    int clock_size_portrait = 34;
    double clock_duration = 3.5;
    int card_size_landscape = 76;
    int card_size_portrait = 68;
    std::string card_bg = "#181B19";

    // 6. Live preview
    int live_resolution = 360;
    int live_max_ram_mb = 1536;
    int live_window_width_landscape = 960;
    int live_window_width_portrait = 500;
    int live_window_max_height = 840;
    int live_nudge_radius = 25;
    double live_nudge_sigma2 = 200.0;
    double live_nudge_xy_step = 8.0;
    double live_nudge_angle_step = 0.006;
};

export struct ProjectConfig {
    std::string default_script = "project.txt";
    std::filesystem::path music_directory;
    std::vector<std::filesystem::path> media_directories;
    KeyValueMap speakers = {{"GROUP", "#FFFFFF"}};
    std::unordered_map<std::string, int> start_clocks;
};

export struct Workspace {
    std::filesystem::path edit_directory;
    std::filesystem::path root_directory;
    std::filesystem::path work_directory;
    std::filesystem::path trf_raw_directory;
    std::filesystem::path trf_gimbal_directory;
    std::filesystem::path output_directory;
    ProjectConfig config;
    EngineDefaults defaults;
    std::vector<std::filesystem::path> search_directories;

    static Result<Workspace> open();
    Result<std::filesystem::path> resolve_media(std::string_view name) const;
    Result<std::filesystem::path> resolve_audio(std::string_view name) const;
    std::string media_key(const std::filesystem::path& source) const;
    std::optional<std::filesystem::path> find_music(std::string_view name) const;
};

export struct MediaInfo {
    int width = 0;
    int height = 0;
    double duration = 0.0;
    bool vertical = false;
    bool has_audio = false;
    std::optional<int> start_clock_seconds;
};

export struct RenderConfig {
    int width = 640;
    int height = 360;
    int short_side = 360;
    int fps = 30;
    int crf = 24;
    int workers = 4;
    bool stabilize = true;
    bool loudnorm = false;
    bool custom_crf = false;
    bool qsv_icq = false;
    double qsv_final_mbps = 12.0;
    double qsv_intermediate_mbps = 22.0;
    int qsv_final_max_mbps = 28;
    int qsv_intermediate_max_mbps = 45;
    int intermediate_crf_delta = 4;
    int intermediate_crf_min = 14;
    std::string codec = "x264";
    std::string preset = "ultrafast";
    std::string audio_bitrate = "128k";
    std::string tag;
};

constexpr int SecondsPerDay = 86400;

int local_utc_offset_seconds() {
    static const int cached_offset = [] {
        std::time_t now = std::time(nullptr);
        std::tm* utc_pointer = std::gmtime(&now);
        if (!utc_pointer) return 0;
        std::tm utc_time = *utc_pointer;
        utc_time.tm_isdst = -1;
        std::time_t utc_as_local = std::mktime(&utc_time);
        return int(std::llround(std::difftime(now, utc_as_local)));
    }();
    return cached_offset;
}

std::optional<int> parse_clock_seconds(std::string_view text) {
    auto parts = split(text, ':');
    if (parts.size() != 2 && parts.size() != 3) return std::nullopt;

    auto hour = parse_number<int>(parts[0], "clock hour");
    auto minute = parse_number<int>(parts[1], "clock minute");
    int second = 0;
    if (parts.size() == 3) {
        auto parsed = parse_number<int>(parts[2], "clock second");
        if (!parsed) return std::nullopt;
        second = *parsed;
    }
    if (!hour || !minute) return std::nullopt;
    if (*hour < 0 || *hour > 23 || *minute < 0 || *minute > 59 || second < 0 || second > 59) {
        return std::nullopt;
    }
    return *hour * 3600 + *minute * 60 + second;
}

std::optional<int> utc_date_to_local_seconds(std::string_view date_part, int clock_seconds) {
    if (date_part.size() != 10 || date_part[4] != '-' || date_part[7] != '-') return std::nullopt;
    auto year = parse_number<int>(date_part.substr(0, 4), "iso year");
    auto month = parse_number<int>(date_part.substr(5, 2), "iso month");
    auto day = parse_number<int>(date_part.substr(8, 2), "iso day");
    if (!year || !month || !day || *month < 1 || *month > 12 || *day < 1 || *day > 31) {
        return std::nullopt;
    }

    std::chrono::year_month_day ymd{
        std::chrono::year{*year},
        std::chrono::month{static_cast<unsigned>(*month)},
        std::chrono::day{static_cast<unsigned>(*day)}
    };
    if (!ymd.ok()) return std::nullopt;

    std::chrono::sys_days sd{ymd};
    long long secs = std::chrono::duration_cast<std::chrono::seconds>(sd.time_since_epoch()).count() +
                     static_cast<long long>(clock_seconds);
    std::time_t utc_ts = static_cast<std::time_t>(secs);

    static std::mutex tz_mutex;
    std::lock_guard lock(tz_mutex);
    if (std::tm* local_tm = std::localtime(&utc_ts)) {
        return local_tm->tm_hour * 3600 + local_tm->tm_min * 60 + local_tm->tm_sec;
    }
    return std::nullopt;
}

std::optional<int> parse_iso_clock_seconds(std::string_view text) {
    std::string trimmed = trim(text);
    if (trimmed.size() < 19) return std::nullopt;
    if (trimmed[10] != 'T' && trimmed[10] != 't' && trimmed[10] != ' ') return std::nullopt;

    auto clock = parse_clock_seconds(std::string_view(trimmed).substr(11, 8));
    if (!clock) return std::nullopt;

    int total = *clock;
    if (trimmed.back() == 'Z' || trimmed.back() == 'z') {
        if (auto localized = utc_date_to_local_seconds(std::string_view(trimmed).substr(0, 10), total)) {
            return *localized;
        }
        total = ((total + local_utc_offset_seconds()) % SecondsPerDay + SecondsPerDay) % SecondsPerDay;
    }
    return total;
}

std::filesystem::path resolve_config_path(const std::filesystem::path& base, std::string_view value) {
    auto path = to_path(value);
    return path.is_absolute() ? path : (base / path);
}

Result<ProjectConfig> load_project_config(const std::filesystem::path& config_path,
                                          const std::filesystem::path& root_directory) {
    ProjectConfig config;
    std::error_code error;
    if (!std::filesystem::is_regular_file(config_path, error)) return config;

    auto content = read_text(config_path);
    if (!content) return fail(std::move(content.error()));

    std::istringstream stream(*content);
    int line_number = 0;
    for (std::string raw_line; std::getline(stream, raw_line);) {
        ++line_number;
        std::string line = trim(raw_line);
        if (line.empty() || line[0] == '#') continue;

        auto equals = line.find('=');
        if (equals == std::string::npos || equals == 0) {
            return fail(std::format("project.cfg:{}: expected 'key = value'", line_number));
        }

        std::string key = to_lower(trim(std::string_view(line).substr(0, equals)));
        std::string value = trim(std::string_view(line).substr(equals + 1));

        if (key == "default_script") {
            if (!value.empty()) config.default_script = value;
        } else if (key == "music_dir") {
            if (!value.empty()) config.music_directory = resolve_config_path(root_directory, value);
        } else if (key == "media_dir") {
            if (!value.empty()) config.media_directories.push_back(to_path(value));
        } else if (key == "speaker") {
            auto split_pos = value.find_last_of(" \t");
            if (split_pos == std::string::npos) {
                return fail(std::format("project.cfg:{}: speaker needs '<name> <#RRGGBB>'", line_number));
            }
            std::string name = to_upper(trim(std::string_view(value).substr(0, split_pos)));
            std::string color = trim(std::string_view(value).substr(split_pos + 1));
            if (!name.empty() && !color.empty()) config.speakers[name] = color;
        } else if (key == "clock") {
            auto split_pos = value.find_last_of(" \t");
            if (split_pos == std::string::npos) {
                return fail(std::format("project.cfg:{}: clock needs '<filename> <HH:MM[:SS]>'", line_number));
            }
            std::string filename = to_lower(trim(std::string_view(value).substr(0, split_pos)));
            auto seconds = parse_clock_seconds(trim(std::string_view(value).substr(split_pos + 1)));
            if (!seconds) {
                return fail(std::format("project.cfg:{}: invalid clock time", line_number));
            }
            config.start_clocks[filename] = *seconds;
        } else {
            return fail(std::format("project.cfg:{}: unknown key '{}'", line_number, key));
        }
    }
    return config;
}

std::filesystem::path find_edit_directory() {
    auto exe_dir = executable_directory();
    std::error_code error;
    for (auto dir = exe_dir; !dir.empty(); dir = dir.parent_path()) {
        if (std::filesystem::is_regular_file(dir / "project.cfg", error)) {
            return dir;
        }
        if (dir == dir.parent_path()) break;
    }

    auto parent = exe_dir.parent_path();
    if (to_lower(to_utf8(exe_dir.filename())) == "bin" &&
        to_lower(to_utf8(parent.filename())) == "build" &&
        parent.has_parent_path()) {
        return parent.parent_path();
    }
    return exe_dir;
}

export Result<bool> parse_bool_option(std::string_view value, std::string_view context) {
    std::string low = to_lower(trim(value));
    if (low == "1" || low == "true" || low == "yes" || low == "on") return true;
    if (low == "0" || low == "false" || low == "no" || low == "off") return false;
    return fail(std::format("Invalid boolean '{}' ({})", value, context));
}

Result<EngineDefaults> load_engine_defaults(const std::filesystem::path& config_path) {
    EngineDefaults d;
    std::error_code error;
    if (!std::filesystem::is_regular_file(config_path, error)) return d;

    auto content = read_text(config_path);
    if (!content) return fail(std::move(content.error()));

    std::istringstream stream(*content);
    int line_number = 0;
    for (std::string raw_line; std::getline(stream, raw_line);) {
        ++line_number;
        std::string line = trim(raw_line);
        if (line.empty() || line[0] == '#') continue;

        auto equals = line.find('=');
        if (equals == std::string::npos || equals == 0) {
            return fail(std::format("defaults.cfg:{}: expected 'key = value'", line_number));
        }

        std::string key = to_lower(trim(std::string_view(line).substr(0, equals)));
        std::string value = trim(std::string_view(line).substr(equals + 1));
        std::string ctx = std::format("defaults.cfg:{} {}", line_number, key);

        auto set_int = [&](int& target, int min_v, int max_v) -> Status {
            auto parsed = parse_number<int>(value, ctx);
            if (!parsed) return fail(std::move(parsed.error()));
            target = std::clamp(*parsed, min_v, max_v);
            return {};
        };
        auto set_double = [&](double& target, double min_v, double max_v) -> Status {
            auto parsed = parse_number<double>(value, ctx);
            if (!parsed) return fail(std::move(parsed.error()));
            target = std::clamp(*parsed, min_v, max_v);
            return {};
        };
        auto set_bool = [&](bool& target) -> Status {
            auto parsed = parse_bool_option(value, ctx);
            if (!parsed) return fail(std::move(parsed.error()));
            target = *parsed;
            return {};
        };

        Status st;
        if (key == "fps") st = set_int(d.fps, 1, 240);
        else if (key == "scale_flags_low") d.scale_flags_low = value;
        else if (key == "scale_flags_high") d.scale_flags_high = value;
        else if (key == "unsharp_filter") d.unsharp_filter = value;
        else if (key == "speed_blur_threshold") st = set_double(d.speed_blur_threshold, 1.0, 100.0);
        else if (key == "speed_blur_filter") d.speed_blur_filter = value;
        else if (key == "gimbal_radius") st = set_int(d.gimbal_radius, 3, 300);
        else if (key == "gimbal_shift") st = set_double(d.gimbal_shift, 0.0, 2000.0);
        else if (key == "gimbal_angle") st = set_double(d.gimbal_angle, 0.0, 1.5);
        else if (key == "gimbal_strength") st = set_double(d.gimbal_strength, 0.0, 2.0);
        else if (key == "gimbal_zoom") st = set_double(d.gimbal_zoom, 0.0, 50.0);
        else if (key == "vidstab_shakiness") st = set_int(d.vidstab_shakiness, 1, 10);
        else if (key == "vidstab_accuracy") st = set_int(d.vidstab_accuracy, 1, 15);
        else if (key == "vidstab_stepsize") st = set_int(d.vidstab_stepsize, 1, 32);
        else if (key == "vidstab_interpol") d.vidstab_interpol = to_lower(value);
        else if (key == "vidstab_crop") d.vidstab_crop = to_lower(value);
        else if (key == "motion_margin") st = set_double(d.motion_margin, 0.0, 10.0);
        else if (key == "motion_pad") st = set_double(d.motion_pad, 0.0, 10.0);
        else if (key == "default_resolution") { if (!value.empty()) d.default_resolution = value; }
        else if (key == "low_codec" || key == "mid_codec" || key == "high_codec") {
            std::string c = to_lower(value);
            if (c != "x264" && c != "qsv") {
                return fail(std::format("defaults.cfg:{}: invalid codec '{}' (expected x264 or qsv)", line_number, value));
            }
            if (key == "low_codec") d.low_codec = std::move(c);
            else if (key == "mid_codec") d.mid_codec = std::move(c);
            else d.high_codec = std::move(c);
        }
        else if (key == "low_preset") d.low_preset = to_lower(value);
        else if (key == "low_crf") st = set_int(d.low_crf, 0, 51);
        else if (key == "low_audio_bitrate") d.low_audio_bitrate = value;
        else if (key == "low_stabilize") st = set_bool(d.low_stabilize);
        else if (key == "mid_preset") d.mid_preset = to_lower(value);
        else if (key == "mid_crf") st = set_int(d.mid_crf, 0, 51);
        else if (key == "mid_audio_bitrate") d.mid_audio_bitrate = value;
        else if (key == "mid_stabilize") st = set_bool(d.mid_stabilize);
        else if (key == "high_preset") d.high_preset = to_lower(value);
        else if (key == "high_crf") st = set_int(d.high_crf, 0, 51);
        else if (key == "high_audio_bitrate") d.high_audio_bitrate = value;
        else if (key == "high_stabilize") st = set_bool(d.high_stabilize);
        else if (key == "high_loudnorm") st = set_bool(d.high_loudnorm);
        else if (key == "qsv_final_mbps") st = set_double(d.qsv_final_mbps, 1.0, 200.0);
        else if (key == "qsv_intermediate_mbps") st = set_double(d.qsv_intermediate_mbps, 1.0, 200.0);
        else if (key == "qsv_final_max_mbps") st = set_int(d.qsv_final_max_mbps, 2, 200);
        else if (key == "qsv_intermediate_max_mbps") st = set_int(d.qsv_intermediate_max_mbps, 2, 200);
        else if (key == "intermediate_crf_delta") st = set_int(d.intermediate_crf_delta, 0, 20);
        else if (key == "intermediate_crf_min") st = set_int(d.intermediate_crf_min, 0, 51);
        else if (key == "workers_x264") st = set_int(d.workers_x264, 1, 64);
        else if (key == "workers_qsv") st = set_int(d.workers_qsv, 1, 16);
        else if (key == "threads_card") st = set_int(d.threads_card, 1, 64);
        else if (key == "threads_clip") st = set_int(d.threads_clip, 1, 64);
        else if (key == "threads_detect") st = set_int(d.threads_detect, 1, 64);
        else if (key == "threads_final") st = set_int(d.threads_final, 1, 64);
        else if (key == "audio_polish_filter") d.audio_polish_filter = value;
        else if (key == "audio_fast_speed_threshold") st = set_double(d.audio_fast_speed_threshold, 1.0, 100.0);
        else if (key == "audio_fast_gain_db") st = set_double(d.audio_fast_gain_db, -80.0, 20.0);
        else if (key == "loudnorm_i") st = set_double(d.loudnorm_i, -70.0, -5.0);
        else if (key == "loudnorm_tp") st = set_double(d.loudnorm_tp, -9.0, 0.0);
        else if (key == "loudnorm_lra") st = set_double(d.loudnorm_lra, 1.0, 50.0);
        else if (key == "audio_duck_db") st = set_double(d.audio_duck_db, -60.0, 0.0);
        else if (key == "audio_threshold_db") st = set_double(d.audio_threshold_db, -90.0, 0.0);
        else if (key == "audio_attack_ms") st = set_double(d.audio_attack_ms, 1.0, 2000.0);
        else if (key == "audio_release_ms") st = set_double(d.audio_release_ms, 1.0, 5000.0);
        else if (key == "audio_ceiling_db") st = set_double(d.audio_ceiling_db, -20.0, 0.0);
        else if (key == "audio_rms_ms") st = set_double(d.audio_rms_ms, 1.0, 500.0);
        else if (key == "audio_lookahead_ms") st = set_double(d.audio_lookahead_ms, 0.0, 500.0);
        else if (key == "journal_bg") d.journal_bg = value;
        else if (key == "journal_border") d.journal_border = value;
        else if (key == "journal_frame_h") st = set_int(d.journal_frame_h, 64, 1080);
        else if (key == "journal_pos_x") st = set_int(d.journal_pos_x, 0, 1920);
        else if (key == "blur_border") d.blur_border = value;
        else if (key == "blur_frame_w") st = set_int(d.blur_frame_w, 64, 1920);
        else if (key == "blur_bg_filter") d.blur_bg_filter = value;
        else if (key == "font_name") { if (!value.empty()) d.font_name = value; }
        else if (key == "sub_size_landscape") st = set_int(d.sub_size_landscape, 8, 200);
        else if (key == "sub_size_portrait") st = set_int(d.sub_size_portrait, 8, 200);
        else if (key == "sub_y_landscape") st = set_double(d.sub_y_landscape, 5.0, 99.0);
        else if (key == "sub_y_portrait") st = set_double(d.sub_y_portrait, 5.0, 99.0);
        else if (key == "note_size") st = set_int(d.note_size, 8, 200);
        else if (key == "note_color") d.note_color = value;
        else if (key == "clock_size_landscape") st = set_int(d.clock_size_landscape, 8, 200);
        else if (key == "clock_size_portrait") st = set_int(d.clock_size_portrait, 8, 200);
        else if (key == "clock_duration") st = set_double(d.clock_duration, 0.2, 60.0);
        else if (key == "card_size_landscape") st = set_int(d.card_size_landscape, 8, 300);
        else if (key == "card_size_portrait") st = set_int(d.card_size_portrait, 8, 300);
        else if (key == "card_bg") d.card_bg = value;
        else if (key == "live_resolution") st = set_int(d.live_resolution, 120, 720);
        else if (key == "live_max_ram_mb") st = set_int(d.live_max_ram_mb, 64, 16384);
        else if (key == "live_window_width_landscape") st = set_int(d.live_window_width_landscape, 240, 3840);
        else if (key == "live_window_width_portrait") st = set_int(d.live_window_width_portrait, 200, 2160);
        else if (key == "live_window_max_height") st = set_int(d.live_window_max_height, 240, 2160);
        else if (key == "live_nudge_radius") st = set_int(d.live_nudge_radius, 1, 300);
        else if (key == "live_nudge_sigma2") st = set_double(d.live_nudge_sigma2, 1.0, 100000.0);
        else if (key == "live_nudge_xy_step") st = set_double(d.live_nudge_xy_step, 0.5, 200.0);
        else if (key == "live_nudge_angle_step") st = set_double(d.live_nudge_angle_step, 0.0005, 0.2);
        else return fail(std::format("defaults.cfg:{}: unknown key '{}'", line_number, key));

        if (!st) return fail(std::move(st.error()));
    }
    return d;
}

Result<Workspace> Workspace::open() {
    Workspace workspace;
    workspace.edit_directory = find_edit_directory();
    workspace.root_directory = workspace.edit_directory.has_parent_path()
        ? workspace.edit_directory.parent_path()
        : workspace.edit_directory;
    workspace.work_directory = workspace.edit_directory / "work";
    workspace.trf_raw_directory = workspace.work_directory / "trf_raw";
    workspace.trf_gimbal_directory = workspace.work_directory / "trf_gimbal";
    workspace.output_directory = workspace.edit_directory / "out";

    auto loaded = load_project_config(workspace.edit_directory / "project.cfg", workspace.root_directory);
    if (!loaded) return fail(std::move(loaded.error()));
    workspace.config = std::move(*loaded);

    std::error_code cfg_err;
    auto defaults_path = workspace.edit_directory / "defaults.cfg";
    if (!std::filesystem::is_regular_file(defaults_path, cfg_err)) {
        auto exe_defaults = executable_directory() / "defaults.cfg";
        if (std::filesystem::is_regular_file(exe_defaults, cfg_err)) {
            defaults_path = exe_defaults;
        }
    }
    auto loaded_defaults = load_engine_defaults(defaults_path);
    if (!loaded_defaults) return fail(std::move(loaded_defaults.error()));
    workspace.defaults = std::move(*loaded_defaults);

    for (const auto& folder : workspace.config.media_directories) {
        workspace.search_directories.push_back(
            folder.is_absolute() ? folder : (workspace.root_directory / folder));
    }
    workspace.search_directories.push_back(workspace.root_directory);

    std::error_code error;
    for (const auto& directory : {
             workspace.work_directory,
             workspace.trf_raw_directory,
             workspace.trf_gimbal_directory,
             workspace.output_directory}) {
        std::filesystem::create_directories(directory, error);
    }
    return workspace;
}

Result<std::filesystem::path> Workspace::resolve_media(std::string_view name) const {
    auto path = to_path(name);
    std::error_code error;
    if (path.is_absolute() && std::filesystem::is_regular_file(path, error)) {
        auto canonical = std::filesystem::weakly_canonical(path, error);
        return error ? path : canonical;
    }
    for (const auto& directory : search_directories) {
        auto candidate = directory / path;
        if (std::filesystem::is_regular_file(candidate, error)) {
            auto canonical = std::filesystem::weakly_canonical(candidate, error);
            return error ? candidate : canonical;
        }
    }
    return fail(std::format("Media file not found: {}", name));
}

Result<std::filesystem::path> Workspace::resolve_audio(std::string_view name) const {
    if (auto media = resolve_media(name)) return media;

    auto local = edit_directory / to_path(name);
    std::error_code error;
    if (std::filesystem::is_regular_file(local, error)) {
        auto canonical = std::filesystem::weakly_canonical(local, error);
        return error ? local : canonical;
    }

    if (auto music = find_music(name)) return *music;
    return fail(std::format("Audio file not found: {}", name));
}

std::string Workspace::media_key(const std::filesystem::path& source) const {
    std::error_code error;
    auto canonical = std::filesystem::weakly_canonical(source, error);
    if (error) canonical = source;
    auto relative = std::filesystem::relative(canonical, root_directory, error);
    return to_lower(to_posix(!error && !relative.empty() ? relative : canonical));
}

std::optional<std::filesystem::path> Workspace::find_music(std::string_view name) const {
    auto direct = to_path(name);
    std::error_code error;
    if (std::filesystem::is_regular_file(direct, error)) return direct;
    if (config.music_directory.empty() || !std::filesystem::exists(config.music_directory, error)) {
        return std::nullopt;
    }

    std::string target_name = to_lower(to_utf8(direct.filename()));
    for (const auto& entry : std::filesystem::recursive_directory_iterator(config.music_directory, error)) {
        if (entry.is_regular_file(error) && to_lower(to_utf8(entry.path().filename())) == target_name) {
            return entry.path();
        }
    }
    return std::nullopt;
}

int read_jpeg_orientation(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    std::uint8_t marker[2]{};
    if (!stream.read(reinterpret_cast<char*>(marker), 2) || marker[0] != 0xFF || marker[1] != 0xD8) {
        return 1;
    }

    while (stream.read(reinterpret_cast<char*>(marker), 2)) {
        while (marker[0] == 0xFF && marker[1] == 0xFF) {
            if (!stream.read(reinterpret_cast<char*>(&marker[1]), 1)) return 1;
        }
        if (marker[0] != 0xFF || marker[1] == 0xDA || marker[1] == 0xD9) break;

        std::uint8_t length_bytes[2]{};
        if (!stream.read(reinterpret_cast<char*>(length_bytes), 2)) break;
        std::uint16_t segment_length = std::uint16_t((length_bytes[0] << 8) | length_bytes[1]);
        if (segment_length < 2) break;

        if (marker[1] == 0xE1 && segment_length > 8) {
            std::vector<std::uint8_t> payload(segment_length - 2);
            if (!stream.read(reinterpret_cast<char*>(payload.data()), std::streamsize(payload.size()))) break;
            if (payload.size() >= 14 && std::memcmp(payload.data(), "Exif\0\0", 6) == 0) {
                const std::uint8_t* tiff = payload.data() + 6;
                std::size_t tiff_size = payload.size() - 6;
                bool little_endian = (tiff[0] == 'I' && tiff[1] == 'I');
                if (!little_endian && !(tiff[0] == 'M' && tiff[1] == 'M')) return 1;

                auto read_u16 = [&](std::size_t offset) -> std::uint16_t {
                    return little_endian
                        ? std::uint16_t(tiff[offset] | (tiff[offset + 1] << 8))
                        : std::uint16_t((tiff[offset] << 8) | tiff[offset + 1]);
                };
                auto read_u32 = [&](std::size_t offset) -> std::uint32_t {
                    return little_endian
                        ? (std::uint32_t(tiff[offset]) | (std::uint32_t(tiff[offset + 1]) << 8) |
                           (std::uint32_t(tiff[offset + 2]) << 16) | (std::uint32_t(tiff[offset + 3]) << 24))
                        : ((std::uint32_t(tiff[offset]) << 24) | (std::uint32_t(tiff[offset + 1]) << 16) |
                           (std::uint32_t(tiff[offset + 2]) << 8) | std::uint32_t(tiff[offset + 3]));
                };

                std::size_t ifd_offset = read_u32(4);
                if (ifd_offset <= tiff_size && tiff_size - ifd_offset >= 2) {
                    std::uint16_t entry_count = read_u16(ifd_offset);
                    for (std::uint16_t i = 0; i < entry_count; ++i) {
                        std::size_t entry = ifd_offset + 2 + std::size_t(i) * 12;
                        if (entry > tiff_size || tiff_size - entry < 12) break;
                        if (read_u16(entry) == 0x0112) return read_u16(entry + 8);
                    }
                }
            }
            return 1;
        }
        stream.seekg(std::streamoff(segment_length - 2), std::ios::cur);
    }
    return 1;
}

export Result<MediaInfo> probe_media(const std::filesystem::path& path) {
    auto output = capture_text({
        "ffprobe", "-v", "error",
        "-show_entries",
        "format=duration:format_tags=creation_time:stream=codec_type,width,height,duration:stream_tags=rotate,creation_time:stream_side_data=rotation",
        "-of", "default=noprint_wrappers=0", to_utf8(path)
    });
    if (!output) return fail(std::move(output.error()));

    MediaInfo info;
    int rotation = 0;
    bool has_rotation = false;
    bool found_video = false;
    double stream_duration = 0.0;
    double format_duration = 0.0;

    enum class Section { None, Stream, Format };
    Section section = Section::None;
    std::string cur_type;
    int cur_width = 0;
    int cur_height = 0;
    double cur_duration = 0.0;
    int cur_rotation = 0;
    bool cur_has_rotation = false;
    std::optional<int> cur_clock;

    auto commit_stream = [&]() {
        if (cur_type == "audio") {
            info.has_audio = true;
        } else if (cur_type == "video" && !found_video) {
            found_video = true;
            info.width = cur_width;
            info.height = cur_height;
            stream_duration = cur_duration;
            rotation = cur_rotation;
            has_rotation = cur_has_rotation;
            if (!info.start_clock_seconds && cur_clock) info.start_clock_seconds = cur_clock;
        }
        cur_type.clear();
        cur_width = 0;
        cur_height = 0;
        cur_duration = 0.0;
        cur_rotation = 0;
        cur_has_rotation = false;
        cur_clock.reset();
    };

    std::istringstream stream(*output);
    for (std::string raw_line; std::getline(stream, raw_line);) {
        std::string line = trim(raw_line);
        if (line.empty()) continue;

        if (line == "[STREAM]") {
            section = Section::Stream;
            cur_type.clear();
            cur_width = 0;
            cur_height = 0;
            cur_duration = 0.0;
            cur_rotation = 0;
            cur_has_rotation = false;
            cur_clock.reset();
            continue;
        }
        if (line == "[/STREAM]") {
            commit_stream();
            section = Section::None;
            continue;
        }
        if (line == "[FORMAT]") {
            section = Section::Format;
            continue;
        }
        if (line == "[/FORMAT]") {
            section = Section::None;
            continue;
        }
        if (line.front() == '[') continue;

        auto equals = line.find('=');
        if (equals == std::string::npos) continue;

        std::string key = to_lower(trim(std::string_view(line).substr(0, equals)));
        std::string value = trim(std::string_view(line).substr(equals + 1));
        if (value.empty() || value == "N/A") continue;

        if (section == Section::Stream) {
            if (key == "codec_type") {
                cur_type = to_lower(value);
            } else if (key == "width") {
                if (auto parsed = parse_number<int>(value, "ffprobe width")) cur_width = *parsed;
            } else if (key == "height") {
                if (auto parsed = parse_number<int>(value, "ffprobe height")) cur_height = *parsed;
            } else if (key == "duration") {
                if (auto parsed = parse_number<double>(value, "ffprobe duration")) cur_duration = *parsed;
            } else if (key == "tag:rotate" || key == "rotation") {
                if (auto parsed = parse_number<double>(value, "ffprobe rotation")) {
                    cur_rotation = int(std::lround(*parsed));
                    cur_has_rotation = true;
                }
            } else if (key == "tag:creation_time" && !cur_clock) {
                cur_clock = parse_iso_clock_seconds(value);
            }
        } else if (section == Section::Format) {
            if (key == "duration") {
                if (auto parsed = parse_number<double>(value, "ffprobe duration")) format_duration = *parsed;
            } else if (key == "tag:creation_time" && !info.start_clock_seconds) {
                info.start_clock_seconds = parse_iso_clock_seconds(value);
            }
        }
    }

    info.duration = stream_duration > 0.0 ? stream_duration : format_duration;
    if (std::abs(rotation) % 180 == 90) {
        std::swap(info.width, info.height);
    } else if (!has_rotation) {
        std::string extension = to_lower(to_utf8(path.extension()));
        if (extension == ".jpg" || extension == ".jpeg") {
            int orientation = read_jpeg_orientation(path);
            if (orientation >= 5 && orientation <= 8) std::swap(info.width, info.height);
        }
    }
    info.vertical = info.height > info.width;
    return info;
}

export Result<double> probe_duration(const std::filesystem::path& path) {
    auto stream_text = capture_text({
        "ffprobe", "-v", "error", "-select_streams", "v:0",
        "-show_entries", "stream=duration",
        "-of", "default=noprint_wrappers=1:nokey=1", to_utf8(path)
    });
    if (stream_text) {
        std::string trimmed = trim(*stream_text);
        if (!trimmed.empty() && trimmed != "N/A") {
            if (auto duration = parse_number<double>(trimmed, "stream duration")) return *duration;
        }
    }

    auto format_text = capture_text({
        "ffprobe", "-v", "error",
        "-show_entries", "format=duration",
        "-of", "default=noprint_wrappers=1:nokey=1", to_utf8(path)
    });
    if (!format_text) return fail(std::move(format_text.error()));
    return parse_number<double>(*format_text, "format duration");
}

export Result<RenderConfig> build_render_config(std::string_view resolution,
                                                bool portrait,
                                                int stabilize_override,
                                                std::string_view codec_override,
                                                int crf_override,
                                                int workers,
                                                const EngineDefaults& defaults = {}) {
    RenderConfig config;
    config.fps = std::clamp(defaults.fps, 1, 240);
    config.workers = std::max(1, workers);
    config.qsv_final_mbps = defaults.qsv_final_mbps;
    config.qsv_intermediate_mbps = defaults.qsv_intermediate_mbps;
    config.qsv_final_max_mbps = defaults.qsv_final_max_mbps;
    config.qsv_intermediate_max_mbps = defaults.qsv_intermediate_max_mbps;
    config.intermediate_crf_delta = defaults.intermediate_crf_delta;
    config.intermediate_crf_min = defaults.intermediate_crf_min;

    std::string text = to_lower(trim(resolution));
    int raw_width = 0;
    int raw_height = 0;

    if (auto cross = text.find('x'); cross != std::string::npos) {
        auto parsed_w = parse_number<int>(std::string_view(text).substr(0, cross), "--resolution width");
        auto parsed_h = parse_number<int>(std::string_view(text).substr(cross + 1), "--resolution height");
        if (!parsed_w) return fail(std::move(parsed_w.error()));
        if (!parsed_h) return fail(std::move(parsed_h.error()));
        raw_width = *parsed_w;
        raw_height = *parsed_h;
    } else {
        if (!text.empty() && text.back() == 'p') text.pop_back();
        auto parsed_side = parse_number<int>(text, "--resolution");
        if (!parsed_side) return fail(std::move(parsed_side.error()));
        int long_side = int(std::lround(*parsed_side * 16.0 / 9.0));
        raw_width = portrait ? *parsed_side : long_side;
        raw_height = portrait ? long_side : *parsed_side;
    }

    if (raw_width < 16 || raw_height < 16) {
        return fail(std::format("Invalid --resolution '{}': dimensions must be at least 16x16", resolution));
    }

    config.width = even_size(raw_width);
    config.height = even_size(raw_height);
    config.short_side = std::min(config.width, config.height);

    if (config.short_side <= 240) {
        config.stabilize = defaults.low_stabilize;
        config.codec = defaults.low_codec;
        config.preset = defaults.low_preset;
        config.crf = defaults.low_crf;
        config.audio_bitrate = defaults.low_audio_bitrate;
    } else if (config.short_side <= 540) {
        config.stabilize = defaults.mid_stabilize;
        config.codec = defaults.mid_codec;
        config.preset = defaults.mid_preset;
        config.crf = defaults.mid_crf;
        config.audio_bitrate = defaults.mid_audio_bitrate;
    } else {
        config.stabilize = defaults.high_stabilize;
        config.codec = defaults.high_codec;
        config.preset = defaults.high_preset;
        config.crf = defaults.high_crf;
        config.audio_bitrate = defaults.high_audio_bitrate;
        config.loudnorm = defaults.high_loudnorm;
    }

    if (stabilize_override >= 0) config.stabilize = (stabilize_override == 1);
    if (codec_override != "auto") config.codec = std::string(codec_override);
    if (crf_override > 0) {
        config.crf = crf_override;
        config.custom_crf = true;
    }
    config.tag = config.fps == 30
        ? std::format("{}x{}", config.width, config.height)
        : std::format("{}x{}_{}fps", config.width, config.height, config.fps);
    return config;
}

export bool has_qsv_encoder() {
    std::string output;
    auto code = run_process({
        "ffmpeg", "-nostdin", "-y", "-hide_banner", "-loglevel", "error",
        "-f", "lavfi", "-i", "color=c=black:s=128x128:r=30:d=0.04",
        "-frames:v", "1", "-c:v", "h264_qsv", "-pix_fmt", "nv12", "-f", "null", "-"
    }, {}, true, &output, nullptr);
    return code.has_value() && *code == 0;
}

export bool has_qsv_icq_encoder() {
    std::string output;
    auto code = run_process({
        "ffmpeg", "-nostdin", "-y", "-hide_banner", "-loglevel", "error",
        "-f", "lavfi", "-i", "color=c=black:s=128x128:r=30:d=0.04",
        "-frames:v", "1", "-c:v", "h264_qsv", "-global_quality", "22", "-pix_fmt", "nv12", "-f", "null", "-"
    }, {}, true, &output, nullptr);
    return code.has_value() && *code == 0;
}

export Status encode_video(std::vector<std::string> command,
                           const RenderConfig& config,
                           bool is_final,
                           const std::filesystem::path& output_path,
                           const std::filesystem::path& working_directory,
                           std::string_view tag) {
    int fps = std::clamp(config.fps, 1, 240);
    std::string fps_str = std::to_string(fps);
    std::string timescale_str = std::to_string(fps * 1000);

    if (config.codec == "qsv") {
        std::string qsv_preset = (config.preset == "ultrafast" || config.preset == "superfast")
            ? "veryfast"
            : config.preset;
        if (config.qsv_icq) {
            int effective_q = (!is_final && config.short_side > 540)
                ? std::max(config.intermediate_crf_min, config.crf - config.intermediate_crf_delta)
                : config.crf;
            command.insert(command.end(), {
                "-c:v", "h264_qsv",
                "-global_quality", std::to_string(effective_q),
                "-preset", qsv_preset,
                "-pix_fmt", "nv12",
                "-fps_mode", "cfr", "-r", fps_str,
                "-video_track_timescale", timescale_str,
                to_utf8(output_path)
            });
        } else {
            double base_mbps = is_final ? config.qsv_final_mbps : config.qsv_intermediate_mbps;
            int max_mbps = is_final ? config.qsv_final_max_mbps : config.qsv_intermediate_max_mbps;
            int megabits = std::clamp(
                int(std::lround(base_mbps * double(config.width) * double(config.height) / 2073600.0)),
                is_final ? 2 : 4, std::max(4, max_mbps));
            command.insert(command.end(), {
                "-c:v", "h264_qsv",
                "-b:v", std::format("{}M", megabits),
                "-maxrate", std::format("{}M", megabits * 4 / 3 + 2),
                "-bufsize", std::format("{}M", megabits * 2),
                "-preset", qsv_preset,
                "-pix_fmt", "nv12",
                "-fps_mode", "cfr", "-r", fps_str,
                "-video_track_timescale", timescale_str,
                to_utf8(output_path)
            });
        }
    } else {
        int effective_crf = (!is_final && config.short_side > 540)
            ? std::max(config.intermediate_crf_min, config.crf - config.intermediate_crf_delta)
            : config.crf;
        command.insert(command.end(), {
            "-c:v", "libx264",
            "-preset", config.preset,
            "-crf", std::to_string(effective_crf),
            "-pix_fmt", "yuv420p",
            "-fps_mode", "cfr", "-r", fps_str,
            "-video_track_timescale", timescale_str,
            to_utf8(output_path)
        });
    }
    return run_checked(command, working_directory, tag);
}
