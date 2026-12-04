export module media.project;

import std;
import core.text;
import core.system;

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
    int crf = 24;
    int workers = 4;
    bool stabilize = true;
    bool loudnorm = false;
    bool custom_crf = false;
    bool qsv_icq = false;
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
                                                int workers) {
    RenderConfig config;
    config.workers = std::max(1, workers);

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
        config.stabilize = false;
        config.codec = "x264";
        config.preset = "ultrafast";
        config.crf = 30;
        config.audio_bitrate = "96k";
    } else if (config.short_side <= 540) {
        config.stabilize = true;
        config.codec = "x264";
        config.preset = "ultrafast";
        config.crf = 24;
        config.audio_bitrate = "128k";
    } else {
        config.stabilize = true;
        config.codec = "qsv";
        config.preset = "medium";
        config.crf = 19;
        config.audio_bitrate = "192k";
        config.loudnorm = true;
    }

    if (stabilize_override >= 0) config.stabilize = (stabilize_override == 1);
    if (codec_override != "auto") config.codec = std::string(codec_override);
    if (crf_override > 0) {
        config.crf = crf_override;
        config.custom_crf = true;
    }
    config.tag = std::format("{}x{}", config.width, config.height);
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
    if (config.codec == "qsv") {
        std::string qsv_preset = (config.preset == "ultrafast" || config.preset == "superfast")
            ? "veryfast"
            : config.preset;
        if (config.qsv_icq) {
            int effective_q = (!is_final && config.short_side > 540)
                ? std::max(14, config.crf - 4)
                : config.crf;
            command.insert(command.end(), {
                "-c:v", "h264_qsv",
                "-global_quality", std::to_string(effective_q),
                "-preset", qsv_preset,
                "-pix_fmt", "nv12",
                "-fps_mode", "cfr", "-r", "30",
                "-video_track_timescale", "30000",
                to_utf8(output_path)
            });
        } else {
            double base_mbps = is_final ? 12.0 : 22.0;
            int max_mbps = is_final ? 28 : 45;
            int megabits = std::clamp(
                int(std::lround(base_mbps * double(config.width) * double(config.height) / 2073600.0)),
                is_final ? 2 : 4, max_mbps);
            command.insert(command.end(), {
                "-c:v", "h264_qsv",
                "-b:v", std::format("{}M", megabits),
                "-maxrate", std::format("{}M", megabits * 4 / 3 + 2),
                "-bufsize", std::format("{}M", megabits * 2),
                "-preset", qsv_preset,
                "-pix_fmt", "nv12",
                "-fps_mode", "cfr", "-r", "30",
                "-video_track_timescale", "30000",
                to_utf8(output_path)
            });
        }
    } else {
        int effective_crf = (!is_final && config.short_side > 540)
            ? std::max(14, config.crf - 4)
            : config.crf;
        command.insert(command.end(), {
            "-c:v", "libx264",
            "-preset", config.preset,
            "-crf", std::to_string(effective_crf),
            "-pix_fmt", "yuv420p",
            "-fps_mode", "cfr", "-r", "30",
            "-video_track_timescale", "30000",
            to_utf8(output_path)
        });
    }
    return run_checked(command, working_directory, tag);
}
