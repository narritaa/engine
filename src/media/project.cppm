export module media.project;

import std;
import core.text;
import core.system;

export struct engine_defaults {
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
    std::string font_name = std::string(default_font());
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
    std::string live_backend = "auto";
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

export struct project_config {
    std::string default_script = "project.txt";
    std::filesystem::path music_directory;
    std::vector<std::filesystem::path> media_directories;
    key_value_map speakers = {{"GROUP", "#FFFFFF"}};
    std::unordered_map<std::string, int> start_clocks;
};

export struct workspace {
    std::filesystem::path edit_directory;
    std::filesystem::path root_directory;
    std::filesystem::path work_directory;
    std::filesystem::path trf_raw_directory;
    std::filesystem::path trf_gimbal_directory;
    std::filesystem::path output_directory;
    project_config config;
    engine_defaults defaults;
    std::vector<std::filesystem::path> search_directories;

    static result<workspace> open();
    result<std::filesystem::path> resolve_media(std::string_view name) const;
    result<std::filesystem::path> resolve_audio(std::string_view name) const;
    std::string media_key(const std::filesystem::path& source) const;
    std::optional<std::filesystem::path> find_music(std::string_view name) const;
};

export struct media_info {
    int width = 0;
    int height = 0;
    double duration = 0.0;
    bool vertical = false;
    bool has_audio = false;
    std::optional<int> start_clock_seconds;
};

export struct render_config {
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

constexpr int seconds_per_day = 86400;

std::mutex probe_cache_mutex;
std::unordered_map<std::string, media_info> probe_cache;

export std::vector<std::string> ffmpeg_base(int threads = 0) {
    std::vector<std::string> command = {
        "ffmpeg", "-nostdin", "-y", "-hide_banner", "-loglevel", "warning"
    };
    if (threads > 0) {
        command.push_back("-threads");
        command.push_back(std::to_string(threads));
    }
    return command;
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
    std::int64_t epoch = std::chrono::duration_cast<std::chrono::seconds>(sd.time_since_epoch()).count() +
                         static_cast<std::int64_t>(clock_seconds);
    if (auto localized = wall_clock::local(epoch)) return static_cast<int>(localized->count());
    return std::nullopt;
}

std::optional<int> parse_iso_clock_seconds(std::string_view text) {
    std::string trimmed = trim(text);
    if (trimmed.size() < 19) return std::nullopt;
    if (trimmed[10] != 'T' && trimmed[10] != 't' && trimmed[10] != ' ') return std::nullopt;

    auto parsed = parse_clock_seconds(std::string_view(trimmed).substr(11, 8));
    if (!parsed) return std::nullopt;

    int total = *parsed;
    if (trimmed.back() == 'Z' || trimmed.back() == 'z') {
        if (auto localized = utc_date_to_local_seconds(std::string_view(trimmed).substr(0, 10), total)) {
            return *localized;
        }
        int offset = static_cast<int>(wall_clock::utc_offset().count());
        total = ((total + offset) % seconds_per_day + seconds_per_day) % seconds_per_day;
    }
    return total;
}

std::filesystem::path resolve_config_path(const std::filesystem::path& base, std::string_view value) {
    auto p = filesystem::path(value);
    return p.is_absolute() ? p : (base / p);
}

result<project_config> load_project_config(const std::filesystem::path& config_path,
                                           const std::filesystem::path& root_directory) {
    project_config config;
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

        auto eq = line.find('=');
        if (eq == std::string::npos || eq == 0) {
            return fail("project.cfg:{}: expected 'key = value'", line_number);
        }

        std::string key = to_lower(trim(std::string_view(line).substr(0, eq)));
        std::string value = trim(std::string_view(line).substr(eq + 1));

        if (key == "default_script") {
            if (!value.empty()) config.default_script = value;
        } else if (key == "music_dir") {
            if (!value.empty()) config.music_directory = resolve_config_path(root_directory, value);
        } else if (key == "media_dir") {
            if (!value.empty()) config.media_directories.push_back(filesystem::path(value));
        } else if (key == "speaker") {
            auto split_pos = value.find_last_of(" \t");
            if (split_pos == std::string::npos) {
                return fail("project.cfg:{}: speaker needs '<name> <#RRGGBB>'", line_number);
            }
            std::string name = to_upper(trim(std::string_view(value).substr(0, split_pos)));
            std::string color = trim(std::string_view(value).substr(split_pos + 1));
            if (!name.empty() && !color.empty()) config.speakers[name] = color;
        } else if (key == "clock") {
            auto split_pos = value.find_last_of(" \t");
            if (split_pos == std::string::npos) {
                return fail("project.cfg:{}: clock needs '<filename> <HH:MM[:SS]>'", line_number);
            }
            std::string filename = to_lower(trim(std::string_view(value).substr(0, split_pos)));
            auto seconds = parse_clock_seconds(trim(std::string_view(value).substr(split_pos + 1)));
            if (!seconds) return fail("project.cfg:{}: invalid clock time", line_number);
            config.start_clocks[filename] = *seconds;
        } else {
            return fail("project.cfg:{}: unknown key '{}'", line_number, key);
        }
    }
    return config;
}

std::filesystem::path find_edit_directory() {
    std::error_code error;
    auto cwd = std::filesystem::current_path(error);
    if (!error && std::filesystem::is_regular_file(cwd / "project.cfg", error)) {
        return cwd;
    }

    auto exe_dir = process::executable().parent_path();
    for (auto dir = exe_dir; !dir.empty(); dir = dir.parent_path()) {
        if (std::filesystem::is_regular_file(dir / "project.cfg", error)) return dir;
        if (dir == dir.parent_path()) break;
    }

    auto parent = exe_dir.parent_path();
    if (to_lower(filesystem::utf8(exe_dir.filename())) == "bin" &&
        to_lower(filesystem::utf8(parent.filename())) == "build" &&
        parent.has_parent_path()) {
        return parent.parent_path();
    }
    return exe_dir;
}

result<engine_defaults> parse_engine_defaults(std::string_view content) {
    struct int_field    { std::string_view key; int engine_defaults::*member; int min_v; int max_v; };
    struct double_field { std::string_view key; double engine_defaults::*member; double min_v; double max_v; };
    struct bool_field   { std::string_view key; bool engine_defaults::*member; };
    struct string_field { std::string_view key; std::string engine_defaults::*member; bool lower; bool non_empty; };

    static constexpr int_field int_fields[] = {
        {"fps",                         &engine_defaults::fps,                         1,    240},
        {"gimbal_radius",               &engine_defaults::gimbal_radius,               3,    300},
        {"vidstab_shakiness",           &engine_defaults::vidstab_shakiness,           1,    10},
        {"vidstab_accuracy",            &engine_defaults::vidstab_accuracy,            1,    15},
        {"vidstab_stepsize",            &engine_defaults::vidstab_stepsize,            1,    32},
        {"low_crf",                     &engine_defaults::low_crf,                     0,    51},
        {"mid_crf",                     &engine_defaults::mid_crf,                     0,    51},
        {"high_crf",                    &engine_defaults::high_crf,                    0,    51},
        {"qsv_final_max_mbps",          &engine_defaults::qsv_final_max_mbps,          2,    200},
        {"qsv_intermediate_max_mbps",   &engine_defaults::qsv_intermediate_max_mbps,   2,    200},
        {"intermediate_crf_delta",      &engine_defaults::intermediate_crf_delta,      0,    20},
        {"intermediate_crf_min",        &engine_defaults::intermediate_crf_min,        0,    51},
        {"workers_x264",                &engine_defaults::workers_x264,                1,    64},
        {"workers_qsv",                 &engine_defaults::workers_qsv,                 1,    16},
        {"threads_card",                &engine_defaults::threads_card,                1,    64},
        {"threads_clip",                &engine_defaults::threads_clip,                1,    64},
        {"threads_detect",              &engine_defaults::threads_detect,              1,    64},
        {"threads_final",               &engine_defaults::threads_final,               1,    64},
        {"journal_frame_h",             &engine_defaults::journal_frame_h,             64,   1080},
        {"journal_pos_x",               &engine_defaults::journal_pos_x,               0,    1920},
        {"blur_frame_w",                &engine_defaults::blur_frame_w,                64,   1920},
        {"sub_size_landscape",          &engine_defaults::sub_size_landscape,          8,    200},
        {"sub_size_portrait",           &engine_defaults::sub_size_portrait,           8,    200},
        {"note_size",                   &engine_defaults::note_size,                   8,    200},
        {"clock_size_landscape",        &engine_defaults::clock_size_landscape,        8,    200},
        {"clock_size_portrait",         &engine_defaults::clock_size_portrait,         8,    200},
        {"card_size_landscape",         &engine_defaults::card_size_landscape,         8,    300},
        {"card_size_portrait",          &engine_defaults::card_size_portrait,          8,    300},
        {"live_resolution",             &engine_defaults::live_resolution,             120,  720},
        {"live_max_ram_mb",             &engine_defaults::live_max_ram_mb,             64,   16384},
        {"live_window_width_landscape", &engine_defaults::live_window_width_landscape, 240,  3840},
        {"live_window_width_portrait",  &engine_defaults::live_window_width_portrait,  200,  2160},
        {"live_window_max_height",      &engine_defaults::live_window_max_height,      240,  2160},
        {"live_nudge_radius",           &engine_defaults::live_nudge_radius,           1,    300},
    };

    static constexpr double_field double_fields[] = {
        {"speed_blur_threshold",       &engine_defaults::speed_blur_threshold,       1.0,    100.0},
        {"gimbal_shift",               &engine_defaults::gimbal_shift,               0.0,    2000.0},
        {"gimbal_angle",               &engine_defaults::gimbal_angle,               0.0,    1.5},
        {"gimbal_strength",            &engine_defaults::gimbal_strength,            0.0,    2.0},
        {"gimbal_zoom",                &engine_defaults::gimbal_zoom,                0.0,    50.0},
        {"motion_margin",              &engine_defaults::motion_margin,              0.0,    10.0},
        {"motion_pad",                 &engine_defaults::motion_pad,                 0.0,    10.0},
        {"qsv_final_mbps",             &engine_defaults::qsv_final_mbps,             1.0,    200.0},
        {"qsv_intermediate_mbps",      &engine_defaults::qsv_intermediate_mbps,      1.0,    200.0},
        {"audio_fast_speed_threshold", &engine_defaults::audio_fast_speed_threshold, 1.0,    100.0},
        {"audio_fast_gain_db",         &engine_defaults::audio_fast_gain_db,         -80.0,  20.0},
        {"loudnorm_i",                 &engine_defaults::loudnorm_i,                 -70.0,  -5.0},
        {"loudnorm_tp",                &engine_defaults::loudnorm_tp,                -9.0,   0.0},
        {"loudnorm_lra",               &engine_defaults::loudnorm_lra,               1.0,    50.0},
        {"audio_duck_db",              &engine_defaults::audio_duck_db,              -60.0,  0.0},
        {"audio_threshold_db",         &engine_defaults::audio_threshold_db,         -90.0,  0.0},
        {"audio_attack_ms",            &engine_defaults::audio_attack_ms,            1.0,    2000.0},
        {"audio_release_ms",           &engine_defaults::audio_release_ms,           1.0,    5000.0},
        {"audio_ceiling_db",           &engine_defaults::audio_ceiling_db,           -20.0,  0.0},
        {"audio_rms_ms",               &engine_defaults::audio_rms_ms,               1.0,    500.0},
        {"audio_lookahead_ms",         &engine_defaults::audio_lookahead_ms,         0.0,    500.0},
        {"sub_y_landscape",            &engine_defaults::sub_y_landscape,            5.0,    99.0},
        {"sub_y_portrait",             &engine_defaults::sub_y_portrait,             5.0,    99.0},
        {"clock_duration",             &engine_defaults::clock_duration,             0.2,    60.0},
        {"live_nudge_sigma2",          &engine_defaults::live_nudge_sigma2,          1.0,    100000.0},
        {"live_nudge_xy_step",         &engine_defaults::live_nudge_xy_step,         0.5,    200.0},
        {"live_nudge_angle_step",      &engine_defaults::live_nudge_angle_step,      0.0005, 0.2},
    };

    static constexpr bool_field bool_fields[] = {
        {"low_stabilize",  &engine_defaults::low_stabilize},
        {"mid_stabilize",  &engine_defaults::mid_stabilize},
        {"high_stabilize", &engine_defaults::high_stabilize},
        {"high_loudnorm",  &engine_defaults::high_loudnorm},
    };

    static constexpr string_field string_fields[] = {
        {"scale_flags_low",     &engine_defaults::scale_flags_low,     false, false},
        {"scale_flags_high",    &engine_defaults::scale_flags_high,    false, false},
        {"unsharp_filter",      &engine_defaults::unsharp_filter,      false, false},
        {"speed_blur_filter",   &engine_defaults::speed_blur_filter,   false, false},
        {"vidstab_interpol",    &engine_defaults::vidstab_interpol,    true,  false},
        {"vidstab_crop",        &engine_defaults::vidstab_crop,        true,  false},
        {"default_resolution",  &engine_defaults::default_resolution,  false, true},
        {"low_preset",          &engine_defaults::low_preset,          true,  false},
        {"low_audio_bitrate",   &engine_defaults::low_audio_bitrate,   false, false},
        {"mid_preset",          &engine_defaults::mid_preset,          true,  false},
        {"mid_audio_bitrate",   &engine_defaults::mid_audio_bitrate,   false, false},
        {"high_preset",         &engine_defaults::high_preset,         true,  false},
        {"high_audio_bitrate",  &engine_defaults::high_audio_bitrate,  false, false},
        {"audio_polish_filter", &engine_defaults::audio_polish_filter, false, false},
        {"journal_bg",          &engine_defaults::journal_bg,          false, false},
        {"journal_border",      &engine_defaults::journal_border,      false, false},
        {"blur_border",         &engine_defaults::blur_border,         false, false},
        {"blur_bg_filter",      &engine_defaults::blur_bg_filter,      false, false},
        {"font_name",           &engine_defaults::font_name,           false, true},
        {"note_color",          &engine_defaults::note_color,          false, false},
        {"card_bg",             &engine_defaults::card_bg,             false, false},
    };

    engine_defaults d;
    std::istringstream stream{std::string(content)};
    int line_number = 0;

    for (std::string raw_line; std::getline(stream, raw_line);) {
        ++line_number;
        std::string line = trim(raw_line);
        if (line.empty() || line[0] == '#') continue;

        auto eq = line.find('=');
        if (eq == std::string::npos || eq == 0) {
            return fail("defaults.cfg:{}: expected 'key = value'", line_number);
        }

        std::string key = to_lower(trim(std::string_view(line).substr(0, eq)));
        std::string value = trim(std::string_view(line).substr(eq + 1));
        std::string ctx = std::format("defaults.cfg:{} {}", line_number, key);

        if (key == "low_codec" || key == "mid_codec" || key == "high_codec") {
            std::string codec = to_lower(value);
            if (codec != "x264" && codec != "qsv") {
                return fail("defaults.cfg:{}: invalid codec '{}' (expected x264 or qsv)", line_number, value);
            }
            if (key == "low_codec") d.low_codec = std::move(codec);
            else if (key == "mid_codec") d.mid_codec = std::move(codec);
            else d.high_codec = std::move(codec);
            continue;
        }
        if (key == "live_backend") {
            std::string backend = to_lower(value);
            if (backend != "auto" && backend != "d3d11" && backend != "gl") {
                return fail("defaults.cfg:{}: invalid live_backend '{}' (expected auto, d3d11, or gl)", line_number, value);
            }
            d.live_backend = std::move(backend);
            continue;
        }

        bool matched = false;
        for (const auto& f : int_fields) {
            if (key == f.key) {
                auto parsed = parse_number<int>(value, ctx);
                if (!parsed) return fail(std::move(parsed.error()));
                d.*(f.member) = std::clamp(*parsed, f.min_v, f.max_v);
                matched = true;
                break;
            }
        }
        if (matched) continue;

        for (const auto& f : double_fields) {
            if (key == f.key) {
                auto parsed = parse_number<double>(value, ctx);
                if (!parsed) return fail(std::move(parsed.error()));
                d.*(f.member) = std::clamp(*parsed, f.min_v, f.max_v);
                matched = true;
                break;
            }
        }
        if (matched) continue;

        for (const auto& f : bool_fields) {
            if (key == f.key) {
                auto parsed = parse_bool(value, ctx);
                if (!parsed) return fail(std::move(parsed.error()));
                d.*(f.member) = *parsed;
                matched = true;
                break;
            }
        }
        if (matched) continue;

        for (const auto& f : string_fields) {
            if (key == f.key) {
                if (!f.non_empty || !value.empty()) {
                    d.*(f.member) = f.lower ? to_lower(value) : value;
                }
                matched = true;
                break;
            }
        }
        if (!matched) return fail("defaults.cfg:{}: unknown key '{}'", line_number, key);
    }
    return d;
}

result<engine_defaults> load_engine_defaults(const std::filesystem::path& config_path) {
    std::error_code error;
    if (!std::filesystem::is_regular_file(config_path, error)) return engine_defaults{};
    auto content = read_text(config_path);
    if (!content) return fail(std::move(content.error()));
    return parse_engine_defaults(*content);
}

result<workspace> workspace::open() {
    workspace ws;
    ws.edit_directory = find_edit_directory();
    ws.root_directory = ws.edit_directory.has_parent_path()
        ? ws.edit_directory.parent_path()
        : ws.edit_directory;
    ws.work_directory = ws.edit_directory / "work";
    ws.trf_raw_directory = ws.work_directory / "trf_raw";
    ws.trf_gimbal_directory = ws.work_directory / "trf_gimbal";
    ws.output_directory = ws.edit_directory / "out";

    auto loaded = load_project_config(ws.edit_directory / "project.cfg", ws.root_directory);
    if (!loaded) return fail(std::move(loaded.error()));
    ws.config = std::move(*loaded);

    std::error_code cfg_err;
    auto defaults_path = ws.edit_directory / "defaults.cfg";
    if (!std::filesystem::is_regular_file(defaults_path, cfg_err)) {
        auto exe_defaults = process::executable().parent_path() / "defaults.cfg";
        if (std::filesystem::is_regular_file(exe_defaults, cfg_err)) {
            defaults_path = exe_defaults;
        }
    }
    auto loaded_defaults = load_engine_defaults(defaults_path);
    if (!loaded_defaults) return fail(std::move(loaded_defaults.error()));
    ws.defaults = std::move(*loaded_defaults);

    for (const auto& folder : ws.config.media_directories) {
        ws.search_directories.push_back(
            folder.is_absolute() ? folder : (ws.root_directory / folder));
    }
    ws.search_directories.push_back(ws.root_directory);

    std::error_code error;
    for (const auto& directory : {
             ws.work_directory,
             ws.trf_raw_directory,
             ws.trf_gimbal_directory,
             ws.output_directory}) {
        std::filesystem::create_directories(directory, error);
    }
    return ws;
}

result<std::filesystem::path> workspace::resolve_media(std::string_view name) const {
    auto p = filesystem::path(name);
    std::error_code error;
    if (p.is_absolute() && std::filesystem::is_regular_file(p, error)) {
        auto canonical = std::filesystem::weakly_canonical(p, error);
        return error ? p : canonical;
    }
    for (const auto& directory : search_directories) {
        auto candidate = directory / p;
        if (std::filesystem::is_regular_file(candidate, error)) {
            auto canonical = std::filesystem::weakly_canonical(candidate, error);
            return error ? candidate : canonical;
        }
    }
    return fail("Media file not found: {}", name);
}

result<std::filesystem::path> workspace::resolve_audio(std::string_view name) const {
    if (auto media = resolve_media(name)) return media;

    auto local = edit_directory / filesystem::path(name);
    std::error_code error;
    if (std::filesystem::is_regular_file(local, error)) {
        auto canonical = std::filesystem::weakly_canonical(local, error);
        return error ? local : canonical;
    }

    if (auto music = find_music(name)) return *music;
    return fail("Audio file not found: {}", name);
}

std::string workspace::media_key(const std::filesystem::path& source) const {
    std::error_code error;
    auto canonical = std::filesystem::weakly_canonical(source, error);
    if (error) canonical = source;
    auto relative = std::filesystem::relative(canonical, root_directory, error);
    return to_lower(to_slash(!error && !relative.empty() ? relative : canonical));
}

std::optional<std::filesystem::path> workspace::find_music(std::string_view name) const {
    auto direct = filesystem::path(name);
    std::error_code error;
    if (std::filesystem::is_regular_file(direct, error)) return direct;
    if (config.music_directory.empty() || !std::filesystem::exists(config.music_directory, error)) {
        return std::nullopt;
    }

    std::string target_name = to_lower(filesystem::utf8(direct.filename()));
    for (const auto& entry : std::filesystem::recursive_directory_iterator(config.music_directory, error)) {
        if (entry.is_regular_file(error) && to_lower(filesystem::utf8(entry.path().filename())) == target_name) {
            return entry.path();
        }
    }
    return std::nullopt;
}

int read_jpeg_orientation(const std::filesystem::path& file_path) {
    std::ifstream stream(file_path, std::ios::binary);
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

std::string probe_cache_key(const std::filesystem::path& file_path) {
    std::string fp = file_fingerprint(file_path);
    if (fp == "0:0") return {};
    return filesystem::utf8(file_path) + "|" + fp;
}

export result<media_info> probe_media(const std::filesystem::path& file_path) {
    std::string cache_key = probe_cache_key(file_path);
    if (!cache_key.empty()) {
        std::lock_guard lock(probe_cache_mutex);
        if (auto found = probe_cache.find(cache_key); found != probe_cache.end()) {
            return found->second;
        }
    }

    auto output = capture_text({
        "ffprobe", "-v", "error",
        "-show_entries",
        "format=duration:format_tags=creation_time:stream=codec_type,width,height,duration:stream_tags=rotate,creation_time:stream_side_data=rotation",
        "-of", "default=noprint_wrappers=0", filesystem::utf8(file_path)
    });
    if (!output) return fail(std::move(output.error()));

    media_info info;
    int rotation = 0;
    bool has_rotation = false;
    bool found_video = false;
    double stream_duration = 0.0;
    double format_duration = 0.0;

    enum class section_kind { none, stream, format };
    section_kind section = section_kind::none;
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
            section = section_kind::stream;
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
            section = section_kind::none;
            continue;
        }
        if (line == "[FORMAT]") {
            section = section_kind::format;
            continue;
        }
        if (line == "[/FORMAT]") {
            section = section_kind::none;
            continue;
        }
        if (line.front() == '[') continue;

        auto eq = line.find('=');
        if (eq == std::string::npos) continue;

        std::string key = to_lower(trim(std::string_view(line).substr(0, eq)));
        std::string value = trim(std::string_view(line).substr(eq + 1));
        if (value.empty() || value == "N/A") continue;

        if (section == section_kind::stream) {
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
        } else if (section == section_kind::format) {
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
        std::string extension = to_lower(filesystem::utf8(file_path.extension()));
        if (extension == ".jpg" || extension == ".jpeg") {
            int orientation = read_jpeg_orientation(file_path);
            if (orientation >= 5 && orientation <= 8) std::swap(info.width, info.height);
        }
    }
    info.vertical = info.height > info.width;

    if (!cache_key.empty()) {
        std::lock_guard lock(probe_cache_mutex);
        probe_cache[cache_key] = info;
    }
    return info;
}

export result<double> probe_duration(const std::filesystem::path& file_path) {
    std::string cache_key = probe_cache_key(file_path);
    if (!cache_key.empty()) {
        std::lock_guard lock(probe_cache_mutex);
        if (auto found = probe_cache.find(cache_key); found != probe_cache.end() && found->second.duration > 0.0) {
            return found->second.duration;
        }
    }

    auto output = capture_text({
        "ffprobe", "-v", "error",
        "-show_entries", "format=duration:stream=codec_type,duration",
        "-of", "default=noprint_wrappers=0", filesystem::utf8(file_path)
    });
    if (!output) return fail(std::move(output.error()));

    enum class section_kind { none, stream, format };
    section_kind section = section_kind::none;
    std::string cur_type;
    double cur_dur = 0.0;
    double video_dur = 0.0;
    double format_dur = 0.0;
    bool found_video = false;

    std::istringstream stream(*output);
    for (std::string raw_line; std::getline(stream, raw_line);) {
        std::string line = trim(raw_line);
        if (line.empty()) continue;
        if (line == "[STREAM]") { section = section_kind::stream; cur_type.clear(); cur_dur = 0.0; continue; }
        if (line == "[/STREAM]") {
            if (cur_type == "video" && !found_video) {
                found_video = true;
                video_dur = cur_dur;
            }
            section = section_kind::none;
            continue;
        }
        if (line == "[FORMAT]") { section = section_kind::format; continue; }
        if (line == "[/FORMAT]") { section = section_kind::none; continue; }

        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = to_lower(trim(std::string_view(line).substr(0, eq)));
        std::string value = trim(std::string_view(line).substr(eq + 1));
        if (value.empty() || value == "N/A") continue;

        if (section == section_kind::stream) {
            if (key == "codec_type") cur_type = to_lower(value);
            else if (key == "duration") {
                if (auto parsed = parse_number<double>(value, "stream duration")) cur_dur = *parsed;
            }
        } else if (section == section_kind::format && key == "duration") {
            if (auto parsed = parse_number<double>(value, "format duration")) format_dur = *parsed;
        }
    }

    double duration = video_dur > 0.0 ? video_dur : format_dur;
    if (duration <= 0.0) return fail("Unable to read duration: {}", filesystem::utf8(file_path));
    return duration;
}

export result<render_config> build_render_config(std::string_view resolution,
                                                 bool portrait,
                                                 std::optional<bool> stabilize_override,
                                                 std::string_view codec_override,
                                                 std::optional<int> crf_override,
                                                 int workers,
                                                 const engine_defaults& defaults = {}) {
    render_config config;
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
        return fail("Invalid --resolution '{}': dimensions must be at least 16x16", resolution);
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

    if (stabilize_override) config.stabilize = *stabilize_override;
    if (codec_override != "auto") config.codec = std::string(codec_override);
    if (crf_override) {
        if (*crf_override < 0 || *crf_override > 51) {
            return fail("Invalid --crf {}: expected 0..51", *crf_override);
        }
        config.crf = *crf_override;
        config.custom_crf = true;
    }
    config.tag = config.fps == 30
        ? std::format("{}x{}", config.width, config.height)
        : std::format("{}x{}_{}fps", config.width, config.height, config.fps);
    return config;
}

bool probe_qsv_mode(bool test_icq) {
    std::vector<std::string> cmd = {
        "ffmpeg", "-nostdin", "-y", "-hide_banner", "-loglevel", "error",
        "-f", "lavfi", "-i", "color=c=black:s=128x128:r=30:d=0.04",
        "-frames:v", "1", "-c:v", "h264_qsv"
    };
    if (test_icq) cmd.insert(cmd.end(), {"-global_quality", "22"});
    cmd.insert(cmd.end(), {"-pix_fmt", "nv12", "-f", "null", "-"});
    std::string output;
    auto code = process::run(cmd, {}, true, &output, nullptr);
    return code.has_value() && *code == 0;
}

export bool has_qsv_encoder() { return probe_qsv_mode(false); }
export bool has_qsv_icq_encoder() { return probe_qsv_mode(true); }

export status encode_video(std::vector<std::string> command,
                           const render_config& config,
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
                filesystem::utf8(output_path)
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
                filesystem::utf8(output_path)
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
            filesystem::utf8(output_path)
        });
    }
    return run_checked(command, working_directory, tag);
}
