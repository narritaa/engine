export module host.project;

import std;
import core.text;
import core.defaults;
import host.system;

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

static constexpr int seconds_per_day = 86400;

static std::mutex probe_cache_mutex;
static std::unordered_map<std::string, media_info> probe_cache;

// --- FFmpeg filter graph builders (derived from pure numeric core.defaults) ---

export std::string build_unsharp_filter(const unsharp& u) {
    if (!u.enabled) return {};
    return std::format("unsharp={}:{}:{}:{}:{}:{}",
                       u.luma_x, u.luma_y, format_number(u.luma_amount, 2),
                       u.chroma_x, u.chroma_y, format_number(u.chroma_amount, 2));
}

export std::string build_polish_filter(const voice_polish& p) {
    if (!p.enabled) return {};
    return std::format(
        "highpass=f={},afftdn=nr={}:nf={},acompressor=threshold={}dB:ratio={}:attack={}:release={}:makeup={}dB",
        format_number(p.highpass, 1),
        format_number(p.denoise.reduction, 1),
        format_number(p.denoise.noise_floor, 1),
        format_number(p.compress.threshold, 1),
        format_number(p.compress.ratio, 2),
        format_number(p.compress.attack, 1),
        format_number(p.compress.release, 1),
        format_number(p.compress.makeup, 1));
}

export std::string build_blur_background_filter(const blur_frame& b) {
    return std::format("boxblur={}:{},eq=brightness={}:saturation={}:contrast={}",
                       b.radius, b.power,
                       format_number(b.brightness, 2),
                       format_number(b.saturation, 2),
                       format_number(b.contrast, 2));
}

export std::string build_speed_blur_filter(const video_defaults& v) {
    return v.speed_blur ? std::string("tblend=all_mode=average") : std::string{};
}

export std::vector<std::string> ffmpeg_base(int threads = 0) {
    std::vector<std::string> command = {"ffmpeg", "-nostdin", "-y", "-hide_banner", "-loglevel", "warning"};
    if (threads > 0) {
        command.push_back("-threads");
        command.push_back(std::to_string(threads));
    }
    return command;
}

static std::optional<int> parse_clock_seconds(std::string_view text) {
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
    if (!hour || !minute || *hour < 0 || *hour > 23 || *minute < 0 || *minute > 59 || second < 0 || second > 59) {
        return std::nullopt;
    }
    return *hour * 3600 + *minute * 60 + second;
}

static std::optional<int> utc_date_to_local_seconds(std::string_view date_part, int clock_seconds) {
    if (date_part.size() != 10 || date_part[4] != '-' || date_part[7] != '-') return std::nullopt;
    auto year = parse_number<int>(date_part.substr(0, 4), "iso year");
    auto month = parse_number<int>(date_part.substr(5, 2), "iso month");
    auto day = parse_number<int>(date_part.substr(8, 2), "iso day");
    if (!year || !month || !day || *month < 1 || *month > 12 || *day < 1 || *day > 31) return std::nullopt;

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

static std::optional<int> parse_iso_clock_seconds(std::string_view text) {
    std::string trimmed = trim(text);
    if (trimmed.size() < 19 || (trimmed[10] != 'T' && trimmed[10] != 't' && trimmed[10] != ' ')) return std::nullopt;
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

static std::filesystem::path resolve_config_path(const std::filesystem::path& base, std::string_view value) {
    auto p = filesystem::path(value);
    return p.is_absolute() ? p : (base / p);
}

static result<project_config> load_project_config(const std::filesystem::path& config_path,
                                                  const std::filesystem::path& root_directory) {
    project_config config;
    std::error_code error;
    if (!std::filesystem::is_regular_file(config_path, error)) return config;

    auto content = read_text(config_path);
    if (!content) return fail(std::move(content.error()));

    std::string err_msg;
    for_each_line(*content, [&](int line_no, std::string_view raw_line) -> bool {
        std::string line = trim(raw_line);
        if (line.empty() || line[0] == '#') return true;

        auto eq = line.find('=');
        if (eq == std::string::npos || eq == 0) {
            err_msg = std::format("project.cfg:{}: expected 'key = value'", line_no);
            return false;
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
                err_msg = std::format("project.cfg:{}: speaker needs '<name> <#RRGGBB>'", line_no);
                return false;
            }
            std::string name = to_upper(trim(std::string_view(value).substr(0, split_pos)));
            std::string color = trim(std::string_view(value).substr(split_pos + 1));
            if (!name.empty() && !color.empty()) config.speakers[name] = color;
        } else if (key == "clock") {
            auto split_pos = value.find_last_of(" \t");
            if (split_pos == std::string::npos) {
                err_msg = std::format("project.cfg:{}: clock needs '<filename> <HH:MM[:SS]>'", line_no);
                return false;
            }
            std::string filename = to_lower(trim(std::string_view(value).substr(0, split_pos)));
            auto seconds = parse_clock_seconds(trim(std::string_view(value).substr(split_pos + 1)));
            if (!seconds) {
                err_msg = std::format("project.cfg:{}: invalid clock time", line_no);
                return false;
            }
            config.start_clocks[filename] = *seconds;
        } else {
            err_msg = std::format("project.cfg:{}: unknown key '{}'", line_no, key);
            return false;
        }
        return true;
    });

    if (!err_msg.empty()) return fail(std::move(err_msg));
    return config;
}

static std::filesystem::path find_edit_directory() {
    std::error_code error;
    auto cwd = std::filesystem::current_path(error);
    if (!error && std::filesystem::is_regular_file(cwd / "project.cfg", error)) return cwd;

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

result<workspace> workspace::open() {
    workspace ws;
    ws.edit_directory = find_edit_directory();
    ws.root_directory = ws.edit_directory.has_parent_path() ? ws.edit_directory.parent_path() : ws.edit_directory;
    ws.work_directory = ws.edit_directory / "work";
    ws.trf_raw_directory = ws.work_directory / "trf_raw";
    ws.trf_gimbal_directory = ws.work_directory / "trf_gimbal";
    ws.output_directory = ws.edit_directory / "out";

    auto loaded = load_project_config(ws.edit_directory / "project.cfg", ws.root_directory);
    if (!loaded) return fail(std::move(loaded.error()));
    ws.config = std::move(*loaded);

    engine_defaults base_defaults;
    base_defaults.layout.style.font = std::string(default_font());

    std::error_code cfg_err;
    auto defaults_path = ws.edit_directory / "defaults.cfg";
    if (!std::filesystem::is_regular_file(defaults_path, cfg_err)) {
        auto exe_defaults = process::executable().parent_path() / "defaults.cfg";
        if (std::filesystem::is_regular_file(exe_defaults, cfg_err)) defaults_path = exe_defaults;
    }
    if (std::filesystem::is_regular_file(defaults_path, cfg_err)) {
        auto content = read_text(defaults_path);
        if (!content) return fail(std::move(content.error()));
        auto parsed = parse_engine_defaults(*content, base_defaults);
        if (!parsed) return fail(std::move(parsed.error()));
        ws.defaults = std::move(*parsed);
    } else {
        ws.defaults = std::move(base_defaults);
    }

    for (const auto& folder : ws.config.media_directories) {
        ws.search_directories.push_back(folder.is_absolute() ? folder : (ws.root_directory / folder));
    }
    ws.search_directories.push_back(ws.root_directory);

    std::error_code error;
    for (const auto& dir : {ws.work_directory, ws.trf_raw_directory, ws.trf_gimbal_directory, ws.output_directory}) {
        std::filesystem::create_directories(dir, error);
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
    for (const auto& dir : search_directories) {
        auto candidate = dir / p;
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
    if (config.music_directory.empty() || !std::filesystem::exists(config.music_directory, error)) return std::nullopt;

    std::string target_name = to_lower(filesystem::utf8(direct.filename()));
    for (const auto& entry : std::filesystem::recursive_directory_iterator(config.music_directory, error)) {
        if (entry.is_regular_file(error) && to_lower(filesystem::utf8(entry.path().filename())) == target_name) {
            return entry.path();
        }
    }
    return std::nullopt;
}

static int read_jpeg_orientation(const std::filesystem::path& file_path) {
    std::ifstream stream(file_path, std::ios::binary);
    std::array<std::uint8_t, 2> marker{};
    if (!stream.read(reinterpret_cast<char*>(marker.data()), 2) || marker[0] != 0xFF || marker[1] != 0xD8) return 1;

    while (stream.read(reinterpret_cast<char*>(marker.data()), 2)) {
        while (marker[0] == 0xFF && marker[1] == 0xFF) {
            if (!stream.read(reinterpret_cast<char*>(&marker[1]), 1)) return 1;
        }
        if (marker[0] != 0xFF || marker[1] == 0xDA || marker[1] == 0xD9) break;

        std::array<std::uint8_t, 2> len_b{};
        if (!stream.read(reinterpret_cast<char*>(len_b.data()), 2)) break;
        std::uint16_t seg_len = std::uint16_t((len_b[0] << 8) | len_b[1]);
        if (seg_len < 2) break;

        if (marker[1] == 0xE1 && seg_len > 8) {
            std::vector<std::uint8_t> payload(seg_len - 2);
            if (!stream.read(reinterpret_cast<char*>(payload.data()), std::streamsize(payload.size()))) break;
            if (payload.size() >= 14 && std::memcmp(payload.data(), "Exif\0\0", 6) == 0) {
                std::span<const std::uint8_t> tiff(payload.data() + 6, payload.size() - 6);
                bool le = (tiff[0] == 'I' && tiff[1] == 'I');
                if (!le && !(tiff[0] == 'M' && tiff[1] == 'M')) return 1;

                auto u16 = [&](std::size_t o) -> std::uint16_t {
                    return le ? std::uint16_t(tiff[o] | (tiff[o + 1] << 8)) : std::uint16_t((tiff[o] << 8) | tiff[o + 1]);
                };
                auto u32 = [&](std::size_t o) -> std::uint32_t {
                    return le
                        ? (std::uint32_t(tiff[o]) | (std::uint32_t(tiff[o + 1]) << 8) | (std::uint32_t(tiff[o + 2]) << 16) | (std::uint32_t(tiff[o + 3]) << 24))
                        : ((std::uint32_t(tiff[o]) << 24) | (std::uint32_t(tiff[o + 1]) << 16) | (std::uint32_t(tiff[o + 2]) << 8) | std::uint32_t(tiff[o + 3]));
                };

                std::size_t ifd = u32(4);
                if (ifd <= tiff.size() && tiff.size() - ifd >= 2) {
                    std::uint16_t count = u16(ifd);
                    for (std::uint16_t i = 0; i < count; ++i) {
                        std::size_t entry = ifd + 2 + std::size_t(i) * 12;
                        if (entry > tiff.size() || tiff.size() - entry < 12) break;
                        if (u16(entry) == 0x0112) return u16(entry + 8);
                    }
                }
            }
            return 1;
        }
        stream.seekg(std::streamoff(seg_len - 2), std::ios::cur);
    }
    return 1;
}

export result<media_info> probe_media(const std::filesystem::path& file_path) {
    std::string fp = file_fingerprint(file_path);
    std::string cache_key = (fp == "0:0") ? std::string{} : (filesystem::utf8(file_path) + "|" + fp);
    if (!cache_key.empty()) {
        std::lock_guard lock(probe_cache_mutex);
        if (auto found = probe_cache.find(cache_key); found != probe_cache.end()) return found->second;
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
    bool has_rotation = false, found_video = false;
    double stream_duration = 0.0, format_duration = 0.0;

    enum class section_kind { none, stream, format };
    section_kind section = section_kind::none;
    std::string cur_type;
    int cur_w = 0, cur_h = 0, cur_rot = 0;
    double cur_dur = 0.0;
    bool cur_has_rot = false;
    std::optional<int> cur_clock;

    auto commit_stream = [&]() {
        if (cur_type == "audio") {
            info.has_audio = true;
        } else if (cur_type == "video" && !found_video) {
            found_video = true;
            info.width = cur_w;
            info.height = cur_h;
            stream_duration = cur_dur;
            rotation = cur_rot;
            has_rotation = cur_has_rot;
            if (!info.start_clock_seconds && cur_clock) info.start_clock_seconds = cur_clock;
        }
        cur_type.clear();
        cur_w = cur_h = cur_rot = 0;
        cur_dur = 0.0;
        cur_has_rot = false;
        cur_clock.reset();
    };

    for_each_line(*output, [&](int, std::string_view raw_line) {
        std::string line = trim(raw_line);
        if (line.empty()) return true;
        if (line == "[STREAM]") { section = section_kind::stream; cur_type.clear(); cur_w = cur_h = cur_rot = 0; cur_dur = 0.0; cur_has_rot = false; cur_clock.reset(); return true; }
        if (line == "[/STREAM]") { commit_stream(); section = section_kind::none; return true; }
        if (line == "[FORMAT]") { section = section_kind::format; return true; }
        if (line == "[/FORMAT]") { section = section_kind::none; return true; }
        if (line.front() == '[') return true;

        auto eq = line.find('=');
        if (eq == std::string::npos) return true;
        std::string key = to_lower(trim(std::string_view(line).substr(0, eq)));
        std::string value = trim(std::string_view(line).substr(eq + 1));
        if (value.empty() || value == "N/A") return true;

        if (section == section_kind::stream) {
            if (key == "codec_type") cur_type = to_lower(value);
            else if (key == "width") { if (auto p = parse_number<int>(value, "ffprobe width")) cur_w = *p; }
            else if (key == "height") { if (auto p = parse_number<int>(value, "ffprobe height")) cur_h = *p; }
            else if (key == "duration") { if (auto p = parse_number<double>(value, "ffprobe duration")) cur_dur = *p; }
            else if (key == "tag:rotate" || key == "rotation") {
                if (auto p = parse_number<double>(value, "ffprobe rotation")) { cur_rot = int(std::lround(*p)); cur_has_rot = true; }
            } else if (key == "tag:creation_time" && !cur_clock) {
                cur_clock = parse_iso_clock_seconds(value);
            }
        } else if (section == section_kind::format) {
            if (key == "duration") { if (auto p = parse_number<double>(value, "ffprobe duration")) format_duration = *p; }
            else if (key == "tag:creation_time" && !info.start_clock_seconds) info.start_clock_seconds = parse_iso_clock_seconds(value);
        }
        return true;
    });

    info.duration = stream_duration > 0.0 ? stream_duration : format_duration;
    if (std::abs(rotation) % 180 == 90) {
        std::swap(info.width, info.height);
    } else if (!has_rotation) {
        std::string ext = to_lower(filesystem::utf8(file_path.extension()));
        if (ext == ".jpg" || ext == ".jpeg") {
            int orient = read_jpeg_orientation(file_path);
            if (orient >= 5 && orient <= 8) std::swap(info.width, info.height);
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
    auto info = probe_media(file_path);
    if (!info) return fail(std::move(info.error()));
    if (info->duration <= 0.0) return fail("Unable to read duration: {}", filesystem::utf8(file_path));
    return info->duration;
}

static bool probe_qsv_mode(bool test_icq) {
    std::vector<std::string> cmd = {
        "ffmpeg", "-nostdin", "-y", "-hide_banner", "-loglevel", "error",
        "-f", "lavfi", "-i", "color=c=black:s=128x128:r=30:d=0.04",
        "-frames:v", "1", "-c:v", "h264_qsv"
    };
    if (test_icq) cmd.insert(cmd.end(), {"-global_quality", "22"});
    cmd.insert(cmd.end(), {"-pix_fmt", "nv12", "-f", "null", "-"});
    auto res = process::run(cmd, {}, true, process::capture_mode::text, false);
    return res.has_value() && res->exit_code == 0;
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
    int effective_crf = (!is_final && config.short_side > 540)
        ? std::max(config.intermediate_crf_min, config.crf - config.intermediate_crf_delta)
        : config.crf;

    if (config.codec == "qsv") {
        std::string qsv_preset = (config.preset == "ultrafast" || config.preset == "superfast") ? "veryfast" : config.preset;
        command.insert(command.end(), {"-c:v", "h264_qsv"});
        if (config.qsv_icq) {
            command.insert(command.end(), {"-global_quality", std::to_string(effective_crf)});
        } else {
            double base_mbps = is_final ? config.qsv.final_mbps : config.qsv.intermediate_mbps;
            int max_mbps = is_final ? config.qsv.final_max_mbps : config.qsv.intermediate_max_mbps;
            int megabits = std::clamp(
                int(std::lround(base_mbps * double(config.width) * double(config.height) / 2073600.0)),
                is_final ? 2 : 4, std::max(4, max_mbps));
            command.insert(command.end(), {
                "-b:v", std::format("{}M", megabits),
                "-maxrate", std::format("{}M", megabits * 4 / 3 + 2),
                "-bufsize", std::format("{}M", megabits * 2)
            });
        }
        command.insert(command.end(), {"-preset", qsv_preset, "-pix_fmt", "nv12"});
    } else {
        command.insert(command.end(), {
            "-c:v", "libx264", "-preset", config.preset,
            "-crf", std::to_string(effective_crf), "-pix_fmt", "yuv420p"
        });
    }

    command.insert(command.end(), {
        "-fps_mode", "cfr", "-r", fps_str,
        "-video_track_timescale", timescale_str,
        filesystem::utf8(output_path)
    });
    return run_checked(command, working_directory, tag);
}
