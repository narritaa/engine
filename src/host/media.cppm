export module host.media;

import std;
import core.text;
import core.defaults;
import core.gimbal;
import core.audio;
import core.script;
import core.subtitle;
import host.system;
import host.project;

export struct motion_window {
    double window_start = 0.0;
    double window_end = 0.0;
    double pre_pad = 0.0;
    double keep_duration = 0.0;
    double decode_start = 0.0;
    double decode_duration = 0.0;
    std::string key;
};

export struct timeline_entry {
    std::size_t clip_index = 0;
    std::filesystem::path video_path;
    double start = 0.0;
    double end = 0.0;
    double duration = 0.0;
    std::optional<int> source_clock_seconds;
};

// --- Script & Gimbal file wrappers ---

export result<script_document> load_script(const std::filesystem::path& file_path,
                                           const key_value_map& default_speakers,
                                           const engine_defaults& defaults = {}) {
    auto content = read_text(file_path);
    if (!content) return fail(std::move(content.error()));
    return parse_script(*content, filesystem::utf8(file_path.filename()), default_speakers, defaults);
}

export result<gimbal_settings> load_gimbal_settings(const std::filesystem::path& file_path,
                                                    gimbal_settings defaults = {}) {
    std::error_code error;
    if (!std::filesystem::is_regular_file(file_path, error)) return defaults;
    auto content = read_text(file_path);
    if (!content) return fail(std::move(content.error()));
    return parse_gimbal_settings(*content, defaults);
}

export result<trf_data> load_trf(const std::filesystem::path& file_path, int frame_width = 0, int frame_height = 0) {
    auto bytes = read_bytes(file_path);
    if (!bytes) return fail("Open TRF failed: {}", filesystem::utf8(file_path));
    auto parsed = parse_trf(*bytes, frame_width, frame_height);
    if (!parsed) return fail("{}: {}", parsed.error(), filesystem::utf8(file_path));
    return parsed;
}

export status save_trf(const trf_data& data, const trajectory& traj, const std::filesystem::path& output_path) {
    return write_bytes(output_path, encode_trf(data, traj));
}

export status save_nudge(const std::filesystem::path& file_path,
                         std::span<const double> nudge_x,
                         std::span<const double> nudge_y,
                         std::span<const double> nudge_angle) {
    bool has_nonzero = false;
    for (std::size_t i = 0; i < nudge_x.size(); ++i) {
        if (nudge_x[i] != 0.0 || nudge_y[i] != 0.0 || nudge_angle[i] != 0.0) { has_nonzero = true; break; }
    }
    if (!has_nonzero) {
        std::error_code error;
        std::filesystem::remove(file_path, error);
        return {};
    }
    return write_bytes(file_path, encode_nudge(nudge_x, nudge_y, nudge_angle));
}

export bool load_nudge(const std::filesystem::path& file_path,
                       std::size_t expected_count,
                       std::vector<double>& nudge_x,
                       std::vector<double>& nudge_y,
                       std::vector<double>& nudge_angle) {
    nudge_x.assign(expected_count, 0.0);
    nudge_y.assign(expected_count, 0.0);
    nudge_angle.assign(expected_count, 0.0);
    auto bytes = read_bytes(file_path);
    return bytes && parse_nudge(*bytes, expected_count, nudge_x, nudge_y, nudge_angle);
}

export motion_window compute_motion_window(const workspace& ws,
                                           const std::filesystem::path& source,
                                           double start_time,
                                           double end_time,
                                           double source_duration) {
    const auto& v = ws.defaults.video;
    const auto& vs = ws.defaults.vidstab;
    double win_start = std::max(0.0, std::round((start_time - vs.margin) * 100.0) / 100.0);
    double win_end = std::min(source_duration, std::round((end_time + vs.margin) * 100.0) / 100.0);
    double pre_pad = std::min(vs.padding, win_start);
    double post_pad = std::min(vs.padding, std::max(0.0, source_duration - win_end));
    double keep_duration = std::max(0.1, win_end - win_start);

    bool default_detect = (v.fps == 30 && vs.shakiness == 10 &&
                           vs.accuracy == 15 && vs.step_size == 6 &&
                           std::abs(vs.padding - 1.0) < 1e-6);
    std::string detect_tag = default_detect
        ? ""
        : std::format("|fps={}|vs={}:{}:{}|pad={}",
                      v.fps, vs.shakiness, vs.accuracy, vs.step_size,
                      format_number(vs.padding, 2));

    return motion_window{
        win_start, win_end, pre_pad, keep_duration,
        std::max(0.0, win_start - pre_pad),
        keep_duration + pre_pad + post_pad,
        hash12(std::format("{}|{}|{}{}", ws.media_key(source), format_number(win_start, 2), format_number(win_end, 2), detect_tag))
    };
}

export result<motion_window> compute_motion_window(const workspace& ws,
                                                   const std::filesystem::path& source,
                                                   double start_time,
                                                   double end_time) {
    auto duration = probe_duration(source);
    if (!duration) return fail(std::move(duration.error()));
    return compute_motion_window(ws, source, start_time, end_time, *duration);
}

export result<std::filesystem::path> ensure_raw_trf(const workspace& ws,
                                                    const std::filesystem::path& source,
                                                    const motion_window& window) {
    auto output_path = ws.trf_raw_directory / ("w_" + window.key + ".trf");
    auto fp_path = ws.trf_raw_directory / ("w_" + window.key + ".fp");
    std::string source_fp = file_fingerprint(source);

    if (valid_file(output_path, 500)) {
        if (auto saved_fp = read_text(fp_path); saved_fp) {
            if (trim(*saved_fp) == source_fp) return output_path;
        } else {
            std::error_code src_err, trf_err;
            if (std::filesystem::last_write_time(source, src_err) <= std::filesystem::last_write_time(output_path, trf_err) &&
                !src_err && !trf_err) {
                (void)write_text(fp_path, source_fp);
                return output_path;
            }
        }
    }

    const auto& d = ws.defaults;
    auto staging = temp_path(output_path);
    auto cmd = ffmpeg_base(d.encode.threads.detect);
    cmd.insert(cmd.end(), {
        "-ss", format_number(window.decode_start),
        "-t", format_number(window.decode_duration),
        "-i", filesystem::utf8(source),
        "-vf", std::format("fps={},vidstabdetect=shakiness={}:accuracy={}:stepsize={}:result={}",
                           d.video.fps, d.vidstab.shakiness, d.vidstab.accuracy, d.vidstab.step_size,
                           escape_filter(filesystem::utf8(staging.filename()))),
        "-f", "null", "-"
    });

    if (auto st = run_checked(cmd, ws.trf_raw_directory, "detect"); !st) return fail(std::move(st.error()));
    if (auto st = filesystem::replace(staging, output_path); !st) return fail(std::move(st.error()));
    (void)write_text(fp_path, source_fp);
    return output_path;
}

// --- Subtitle file wrapper ---

export result<std::size_t> write_subtitles(const std::vector<timeline_entry>& timeline,
                                           const script_document& document,
                                           const project_config& config,
                                           const engine_defaults& defaults,
                                           int play_width,
                                           int play_height,
                                           const std::filesystem::path& ass_path,
                                           const std::filesystem::path& srt_path) {
    std::vector<timeline_clip> clips;
    clips.reserve(timeline.size());
    for (const auto& e : timeline) {
        clips.push_back({e.clip_index, e.start, e.end, e.duration, e.source_clock_seconds});
    }

    auto built = build_subtitles(clips, document, config.start_clocks, defaults, play_width, play_height, !srt_path.empty());
    if (auto st = write_text(ass_path, built.ass, true); !st) return fail(std::move(st.error()));
    if (!srt_path.empty()) {
        if (auto st = write_text(srt_path, built.srt, false); !st) return fail(std::move(st.error()));
    }
    return built.event_count;
}

// --- Streaming WAV / FFmpeg audio mixer wrapper ---

static constexpr double host_sample_rate = 48000.0;
static constexpr std::uint32_t host_sample_rate_hz = 48000;
static constexpr std::uint64_t max_wav_data_bytes = 0xFFFFFF00ULL;
static constexpr std::size_t stream_block_frames = 4096;

struct wav_header_info {
    std::filesystem::path file_path;
    std::uint16_t channels = 0;
    std::streamoff data_offset = 0;
    std::size_t start_frame = 0;
    std::size_t frame_count = 0;
};

static std::optional<wav_header_info> probe_pcm48_wav(const std::filesystem::path& file_path,
                                                      double source_start,
                                                      double duration) {
    if (to_lower(filesystem::utf8(file_path.extension())) != ".wav") return std::nullopt;
    std::error_code error;
    std::uintmax_t file_size = std::filesystem::file_size(file_path, error);
    if (error || file_size < 44) return std::nullopt;

    std::ifstream stream(file_path, std::ios::binary);
    std::array<char, 12> riff{};
    if (!stream.read(riff.data(), 12) ||
        std::memcmp(riff.data(), "RIFF", 4) != 0 ||
        std::memcmp(riff.data() + 8, "WAVE", 4) != 0) {
        return std::nullopt;
    }

    std::uint16_t fmt = 0, ch = 0, bps = 0;
    std::uint32_t rate = 0;
    bool has_fmt = false, has_data = false;
    std::streamoff data_offset = 0;
    std::uint64_t data_size = 0;

    for (std::array<std::uint8_t, 8> chunk{}; stream.read(reinterpret_cast<char*>(chunk.data()), 8);) {
        std::uint32_t size = read_le<std::uint32_t>(chunk, 4);
        std::streampos pos = stream.tellg();
        if (pos < 0 || std::uint64_t(pos) + size > file_size) break;

        if (std::memcmp(chunk.data(), "fmt ", 4) == 0 && size >= 16) {
            std::vector<std::uint8_t> payload(size);
            if (!stream.read(reinterpret_cast<char*>(payload.data()), std::streamsize(size))) break;
            fmt = read_le<std::uint16_t>(payload, 0);
            ch = read_le<std::uint16_t>(payload, 2);
            rate = read_le<std::uint32_t>(payload, 4);
            bps = read_le<std::uint16_t>(payload, 14);
            has_fmt = true;
            if (size & 1) stream.seekg(1, std::ios::cur);
        } else if (std::memcmp(chunk.data(), "data", 4) == 0) {
            data_offset = static_cast<std::streamoff>(pos);
            data_size = size;
            has_data = true;
            stream.seekg(std::streamoff(size + (size & 1)), std::ios::cur);
        } else {
            stream.seekg(std::streamoff(size + (size & 1)), std::ios::cur);
        }
        if (has_fmt && has_data) break;
    }

    if (!has_fmt || !has_data || fmt != 1 || bps != 16 || rate != host_sample_rate_hz || (ch != 1 && ch != 2) || data_size == 0) {
        return std::nullopt;
    }

    std::size_t bpf = std::size_t(ch) * 2;
    std::size_t total = std::size_t(data_size / bpf);
    std::size_t start_f = std::size_t(std::max(0.0, source_start) * host_sample_rate);
    std::size_t wanted = 0;
    if (start_f < total) {
        wanted = duration > 0.0 ? std::min(total - start_f, std::size_t(duration * host_sample_rate)) : (total - start_f);
    }
    return wav_header_info{file_path, ch, data_offset, start_f, wanted};
}

static result<std::vector<float>> decode_pcm_48k_ffmpeg(std::string_view path, double source_start, double duration) {
    std::vector<std::string> cmd = {"ffmpeg", "-v", "error", "-nostdin"};
    if (source_start > 0.0) cmd.insert(cmd.end(), {"-ss", format_number(source_start)});
    cmd.insert(cmd.end(), {"-i", std::string(path)});
    if (duration > 0.0) cmd.insert(cmd.end(), {"-t", format_number(duration)});
    cmd.insert(cmd.end(), {"-vn", "-f", "f32le", "-ac", "2", "-ar", "48000", "pipe:1"});

    auto raw_bytes = capture_bytes(cmd);
    if (!raw_bytes) return fail("Audio decode failed '{}': {}", path, raw_bytes.error());

    std::size_t samples = (raw_bytes->size() / 8) * 2;
    std::vector<float> out(samples);
    for (std::size_t i = 0; i < samples; ++i) out[i] = read_le<float>(*raw_bytes, i * sizeof(float));
    return out;
}

export status mix_audio(const mix_spec& spec, const std::filesystem::path& output_wav, int workers = 4) {
    struct decode_job { std::string path; double source_start; double duration; };
    struct prepared_clip {
        std::size_t bus_idx = 1;
        std::size_t dest_start = 0;
        std::size_t copy_frames = 0;
        std::size_t fade_in_frames = 0;
        std::size_t fade_out_frames = 0;
        float linear_gain = 1.0f;
        std::optional<wav_header_info> wav;
        std::size_t decoded_index = std::numeric_limits<std::size_t>::max();
        std::ifstream stream;
        std::size_t stream_pos = 0;
    };

    std::vector<prepared_clip> clips;
    clips.reserve(spec.clips.size());
    std::vector<decode_job> unique_jobs;
    std::unordered_map<std::string, std::size_t> job_map;

    for (const auto& c : spec.clips) {
        prepared_clip p;
        p.bus_idx = std::size_t(std::clamp(int(c.bus), 0, 2));
        p.dest_start = std::size_t(std::max(0.0, c.timeline_start) * host_sample_rate);
        p.fade_in_frames = std::size_t(std::max(0.0, c.fade_in) * host_sample_rate);
        p.fade_out_frames = std::size_t(std::max(0.0, c.fade_out) * host_sample_rate);
        p.linear_gain = float(std::pow(10.0, c.gain_db / 20.0));

        if (auto wav = probe_pcm48_wav(filesystem::path(c.path), c.source_start, c.duration)) {
            p.copy_frames = wav->frame_count;
            p.wav = std::move(*wav);
        } else {
            std::string key = std::format("{}|{}|{}", c.path, format_number(c.source_start, 4), format_number(c.duration, 4));
            auto [it, inserted] = job_map.emplace(std::move(key), unique_jobs.size());
            if (inserted) unique_jobs.push_back({c.path, c.source_start, c.duration});
            p.decoded_index = it->second;
        }
        clips.push_back(std::move(p));
    }

    std::vector<std::vector<float>> decoded(unique_jobs.size());
    if (auto st = parallel_for(unique_jobs.size(), std::max(1, workers), [&](std::size_t idx) -> status {
            const auto& job = unique_jobs[idx];
            auto samples = decode_pcm_48k_ffmpeg(job.path, job.source_start, job.duration);
            if (!samples) return fail(std::move(samples.error()));
            decoded[idx] = std::move(*samples);
            return {};
        }); !st) return st;

    std::size_t total_frames = std::size_t(std::max(0.0, spec.duration) * host_sample_rate);
    for (auto& p : clips) {
        if (!p.wav) p.copy_frames = decoded[p.decoded_index].size() / 2;
        if (total_frames == 0 && p.copy_frames > 0) total_frames = std::max(total_frames, p.dest_start + p.copy_frames);
    }
    if (total_frames == 0) total_frames = 4800;

    for (auto& p : clips) {
        p.copy_frames = p.dest_start >= total_frames ? 0 : std::min(p.copy_frames, total_frames - p.dest_start);
    }

    std::uint64_t data_bytes_64 = std::uint64_t(total_frames) * 4ULL;
    if (data_bytes_64 > max_wav_data_bytes) return fail("Mixed WAV exceeds 4 GB RIFF limit: {}", filesystem::utf8(output_wav));

    std::error_code error;
    if (output_wav.has_parent_path()) std::filesystem::create_directories(output_wav.parent_path(), error);

    auto staging = temp_path(output_wav);
    {
        std::ofstream out(staging, std::ios::binary | std::ios::trunc);
        if (!out) return fail("Write WAV failed: {}", filesystem::utf8(output_wav));

        std::uint32_t data_bytes = static_cast<std::uint32_t>(data_bytes_64);
        std::array<std::uint8_t, 44> header{};
        std::memcpy(header.data() + 0, "RIFF", 4);
        write_le<std::uint32_t>(header, 4, 36 + data_bytes);
        std::memcpy(header.data() + 8, "WAVEfmt ", 8);
        write_le<std::uint32_t>(header, 16, 16);
        write_le<std::uint16_t>(header, 20, 1);
        write_le<std::uint16_t>(header, 22, 2);
        write_le<std::uint32_t>(header, 24, host_sample_rate_hz);
        write_le<std::uint32_t>(header, 28, host_sample_rate_hz * 4);
        write_le<std::uint16_t>(header, 32, 4);
        write_le<std::uint16_t>(header, 34, 16);
        std::memcpy(header.data() + 36, "data", 4);
        write_le<std::uint32_t>(header, 40, data_bytes);
        out.write(reinterpret_cast<const char*>(header.data()), std::streamsize(header.size()));

        audio_mixer mixer(spec.duck, spec.mutes, total_frames);

        std::array<std::vector<float>, 3> bus_buf;
        for (auto& b : bus_buf) b.resize(stream_block_frames * 2);
        std::vector<std::uint8_t> wav_scratch, pcm_bytes;
        std::vector<std::int16_t> pcm_out;

        auto write_pcm = [&](const std::vector<std::int16_t>& pcm) {
            if (pcm.empty()) return;
            if constexpr (std::endian::native == std::endian::little) {
                out.write(reinterpret_cast<const char*>(pcm.data()), std::streamsize(pcm.size() * sizeof(std::int16_t)));
            } else {
                pcm_bytes.resize(pcm.size() * 2);
                for (std::size_t i = 0; i < pcm.size(); ++i) write_le(pcm_bytes, i * 2, pcm[i]);
                out.write(reinterpret_cast<const char*>(pcm_bytes.data()), std::streamsize(pcm_bytes.size()));
            }
        };

        for (std::size_t block_start = 0; block_start < total_frames; block_start += stream_block_frames) {
            std::size_t block_len = std::min(stream_block_frames, total_frames - block_start);
            std::size_t block_end = block_start + block_len;
            for (auto& b : bus_buf) std::fill_n(b.begin(), block_len * 2, 0.0f);

            for (auto& p : clips) {
                if (p.copy_frames == 0) continue;
                std::size_t clip_end = p.dest_start + p.copy_frames;
                if (block_start >= clip_end) { if (p.stream.is_open()) p.stream.close(); continue; }
                if (block_end <= p.dest_start) continue;

                std::size_t ov_start = std::max(block_start, p.dest_start);
                std::size_t ov_end = std::min(block_end, clip_end);
                std::size_t count = ov_end - ov_start;
                std::size_t k0 = ov_start - p.dest_start;
                std::size_t dst0 = ov_start - block_start;
                auto& target = bus_buf[p.bus_idx];

                auto env_scale = [&](std::size_t k) noexcept {
                    float env = 1.0f;
                    if (p.fade_in_frames > 0 && k < p.fade_in_frames) env *= float(k) / float(p.fade_in_frames);
                    if (p.fade_out_frames > 0 && k + p.fade_out_frames > p.copy_frames) env *= float(p.copy_frames - k) / float(p.fade_out_frames);
                    return p.linear_gain * env;
                };

                if (p.wav) {
                    const auto& w = *p.wav;
                    std::size_t bpf = std::size_t(w.channels) * 2;
                    if (!p.stream.is_open()) {
                        p.stream.open(w.file_path, std::ios::binary);
                        if (!p.stream) { out.close(); std::filesystem::remove(staging, error); return fail("Read WAV failed: {}", filesystem::utf8(w.file_path)); }
                        p.stream.seekg(w.data_offset + std::streamoff((w.start_frame + k0) * bpf));
                        p.stream_pos = k0;
                    } else if (p.stream_pos != k0) {
                        p.stream.seekg(w.data_offset + std::streamoff((w.start_frame + k0) * bpf));
                        p.stream_pos = k0;
                    }

                    wav_scratch.resize(count * bpf);
                    if (!p.stream.read(reinterpret_cast<char*>(wav_scratch.data()), std::streamsize(wav_scratch.size()))) {
                        out.close(); std::filesystem::remove(staging, error);
                        return fail("Read WAV failed: {}", filesystem::utf8(w.file_path));
                    }
                    p.stream_pos += count;

                    for (std::size_t i = 0; i < count; ++i) {
                        float scale = env_scale(k0 + i) / 32768.0f;
                        std::int16_t s0 = read_le<std::int16_t>(wav_scratch, w.channels == 2 ? i * 4 : i * 2);
                        std::int16_t s1 = (w.channels == 2) ? read_le<std::int16_t>(wav_scratch, i * 4 + 2) : s0;
                        target[(dst0 + i) * 2] += float(s0) * scale;
                        target[(dst0 + i) * 2 + 1] += float(s1) * scale;
                    }
                    if (ov_end >= clip_end) p.stream.close();
                } else {
                    const auto& src = decoded[p.decoded_index];
                    for (std::size_t i = 0; i < count; ++i) {
                        float scale = env_scale(k0 + i);
                        target[(dst0 + i) * 2] += src[(k0 + i) * 2] * scale;
                        target[(dst0 + i) * 2 + 1] += src[(k0 + i) * 2 + 1] * scale;
                    }
                }
            }

            mixer.process_block(
                std::span<const float>(bus_buf[0].data(), block_len * 2),
                std::span<const float>(bus_buf[1].data(), block_len * 2),
                std::span<const float>(bus_buf[2].data(), block_len * 2),
                block_len, pcm_out);
            write_pcm(pcm_out);
        }

        mixer.flush(pcm_out);
        write_pcm(pcm_out);
        out.flush();
        if (!out.good()) {
            out.close();
            std::filesystem::remove(staging, error);
            return fail("Flush WAV failed: {}", filesystem::utf8(output_wav));
        }
    }
    return filesystem::replace(staging, output_wav);
}
