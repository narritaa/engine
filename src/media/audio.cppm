export module media.audio;

import std;
import core.text;
import core.system;

export enum class audio_bus {
    dialogue = 0,
    music = 1,
    effects = 2
};

export struct audio_clip {
    audio_bus bus = audio_bus::music;
    std::string path;
    double timeline_start = 0.0;
    double source_start = 0.0;
    double duration = 0.0;
    double gain_db = 0.0;
    double fade_in = 0.0;
    double fade_out = 0.0;
};

export struct mute_region {
    double start = 0.0;
    double end = 0.0;
    double ramp_ms = 40.0;
};

export struct mix_spec {
    double duration = 0.0;
    double duck_db = -11.5;
    double threshold_db = -34.0;
    double attack_ms = 50.0;
    double release_ms = 340.0;
    double ceiling_db = -1.0;
    double rms_ms = 30.0;
    double lookahead_ms = 25.0;
    std::vector<audio_clip> clips;
    std::vector<mute_region> mutes;
};

export struct mixer_params {
    double duck_db = -11.5;
    double threshold_db = -34.0;
    double attack_ms = 50.0;
    double release_ms = 340.0;
    double ceiling_db = -1.0;
    double rms_ms = 30.0;
    double lookahead_ms = 25.0;
};

constexpr double sample_rate = 48000.0;
constexpr std::uint32_t sample_rate_hz = 48000;
constexpr std::uint64_t max_wav_data_bytes = 0xFFFFFF00ULL;
constexpr std::size_t stream_block_frames = 4096;
constexpr std::size_t rms_control_stride = 16;

// --- Sans-I/O streaming DSP mixer (host feeds arbitrary block sizes) ---

export class audio_mixer {
public:
    explicit audio_mixer(const mixer_params& params,
                         std::span<const mute_region> mutes = {},
                         std::size_t max_frames = std::numeric_limits<std::size_t>::max()) {
        duck_linear_ = float(std::pow(10.0, params.duck_db / 20.0));
        threshold_low_ = params.threshold_db - 4.0;
        attack_coeff_ = float(std::exp(-1.0 / (std::max(1.0, params.attack_ms) * 0.001 * sample_rate)));
        release_coeff_ = float(std::exp(-1.0 / (std::max(1.0, params.release_ms) * 0.001 * sample_rate)));
        ceiling_ = float(std::pow(10.0, params.ceiling_db / 20.0));
        knee_start_ = ceiling_ * 0.78f;
        knee_headroom_ = std::max(1e-5f, ceiling_ - knee_start_);

        rms_window_ = std::max<std::size_t>(
            1, std::size_t(std::llround(std::max(1.0, params.rms_ms) * 0.001 * sample_rate)));
        lookahead_ = std::size_t(
            std::llround(std::max(0.0, params.lookahead_ms) * 0.001 * sample_rate));

        rms_ring_.assign(rms_window_, 0.0);
        delay_ring_.resize(lookahead_);

        double max_seconds = max_frames == std::numeric_limits<std::size_t>::max()
            ? 1e12
            : double(max_frames) / sample_rate;
        mutes_.reserve(mutes.size());
        for (const auto& m : mutes) {
            std::size_t s = std::size_t(std::clamp(m.start, 0.0, max_seconds) * sample_rate);
            std::size_t e = std::size_t(std::clamp(m.end, 0.0, max_seconds) * sample_rate);
            if (e <= s) continue;
            std::size_t ramp = std::min(
                std::size_t(std::max(1.0, m.ramp_ms * 0.001 * sample_rate)),
                (e - s) / 2);
            mutes_.push_back({s, e, ramp});
        }
    }

    // Interleaved stereo float spans (size == frame_count * 2, or empty for silence).
    void process_block(std::span<const float> dialogue,
                       std::span<const float> music,
                       std::span<const float> effects,
                       std::size_t frame_count,
                       std::vector<std::int16_t>& out_pcm) {
        out_pcm.clear();
        out_pcm.reserve(frame_count * 2);

        const bool has_dlg = dialogue.size() >= frame_count * 2;
        const bool has_mus = music.size() >= frame_count * 2;
        const bool has_sfx = effects.size() >= frame_count * 2;

        for (std::size_t i = 0; i < frame_count; ++i) {
            frame_sample cur{
                has_dlg ? dialogue[i * 2]     : 0.0f,
                has_dlg ? dialogue[i * 2 + 1] : 0.0f,
                has_mus ? music[i * 2]        : 0.0f,
                has_mus ? music[i * 2 + 1]    : 0.0f,
                has_sfx ? effects[i * 2]      : 0.0f,
                has_sfx ? effects[i * 2 + 1]  : 0.0f
            };
            push_rms(0.5 * (double(cur.dl) * cur.dl + double(cur.dr) * cur.dr));

            if (lookahead_ == 0) {
                emit_frame(cur, out_pcm);
            } else if (delay_count_ < lookahead_) {
                delay_ring_[delay_pos_] = cur;
                delay_pos_ = (delay_pos_ + 1) % lookahead_;
                ++delay_count_;
            } else {
                frame_sample delayed = delay_ring_[delay_pos_];
                delay_ring_[delay_pos_] = cur;
                delay_pos_ = (delay_pos_ + 1) % lookahead_;
                emit_frame(delayed, out_pcm);
            }
        }
    }

    void flush(std::vector<std::int16_t>& out_pcm) {
        out_pcm.clear();
        if (delay_count_ == 0) return;

        out_pcm.reserve(delay_count_ * 2);
        std::size_t read_pos = (delay_count_ < lookahead_) ? 0 : delay_pos_;

        for (std::size_t z = delay_count_; z < lookahead_; ++z) {
            push_rms(0.0);
        }
        for (std::size_t n = 0; n < delay_count_; ++n) {
            push_rms(0.0);
            emit_frame(delay_ring_[read_pos], out_pcm);
            read_pos = (read_pos + 1) % lookahead_;
        }
        delay_count_ = 0;
        delay_pos_ = 0;
    }

private:
    struct frame_sample {
        float dl = 0.0f, dr = 0.0f;
        float ml = 0.0f, mr = 0.0f;
        float sl = 0.0f, sr = 0.0f;
    };

    struct mute_span {
        std::size_t start = 0;
        std::size_t end = 0;
        std::size_t ramp = 0;
    };

    void push_rms(double power) noexcept {
        rolling_power_ = std::max(0.0, rolling_power_ - rms_ring_[rms_pos_] + power);
        rms_ring_[rms_pos_] = power;
        if (++rms_pos_ == rms_window_) rms_pos_ = 0;

        if ((++rms_pushed_ & 0xFFFF) == 0) {
            double sum = 0.0;
            for (double v : rms_ring_) sum += v;
            rolling_power_ = sum;
        }
    }

    float mute_gain(std::size_t frame) const noexcept {
        if (mutes_.empty()) return 1.0f;
        constexpr float pi = std::numbers::pi_v<float>;
        float gain = 1.0f;
        for (const auto& m : mutes_) {
            if (frame < m.start || frame >= m.end) continue;
            if (m.ramp > 0 && frame < m.start + m.ramp) {
                std::size_t k = frame - m.start;
                float factor = 0.5f * (1.0f + std::cos(pi * float(k) / float(m.ramp)));
                gain = std::min(gain, factor);
            } else if (m.ramp > 0 && frame + m.ramp >= m.end) {
                std::size_t k = frame - (m.end - m.ramp);
                float factor = 0.5f * (1.0f - std::cos(pi * float(k) / float(m.ramp)));
                gain = std::min(gain, factor);
            } else {
                return 0.0f;
            }
        }
        return gain;
    }

    float soft_limit(float sample) const noexcept {
        float mag = std::abs(sample);
        if (mag <= knee_start_) return sample;
        return std::copysign(knee_start_ + knee_headroom_ * std::tanh((mag - knee_start_) / knee_headroom_), sample);
    }

    void emit_frame(const frame_sample& s, std::vector<std::int16_t>& out_pcm) noexcept {
        if ((out_index_ % rms_control_stride) == 0) {
            double rms_db = 10.0 * std::log10(rolling_power_ / double(rms_window_) + 1e-12);
            double blend = std::clamp((rms_db - threshold_low_) / 8.0, 0.0, 1.0);
            target_gain_ = 1.0f + float(blend) * (duck_linear_ - 1.0f);
        }

        float coeff = target_gain_ < duck_envelope_ ? attack_coeff_ : release_coeff_;
        duck_envelope_ = coeff * duck_envelope_ + (1.0f - coeff) * target_gain_;
        float music_gain = duck_envelope_ * mute_gain(out_index_);

        float left = std::clamp(soft_limit(s.dl + s.ml * music_gain + s.sl), -1.0f, 1.0f);
        float right = std::clamp(soft_limit(s.dr + s.mr * music_gain + s.sr), -1.0f, 1.0f);
        out_pcm.push_back(static_cast<std::int16_t>(std::clamp(int(std::lround(left * 32767.0f)), -32768, 32767)));
        out_pcm.push_back(static_cast<std::int16_t>(std::clamp(int(std::lround(right * 32767.0f)), -32768, 32767)));
        ++out_index_;
    }

    float duck_linear_ = 1.0f;
    double threshold_low_ = -38.0;
    float attack_coeff_ = 0.0f;
    float release_coeff_ = 0.0f;
    float ceiling_ = 1.0f;
    float knee_start_ = 0.78f;
    float knee_headroom_ = 0.22f;

    std::size_t rms_window_ = 1;
    std::size_t lookahead_ = 0;
    std::vector<double> rms_ring_;
    std::size_t rms_pos_ = 0;
    std::size_t rms_pushed_ = 0;
    double rolling_power_ = 0.0;

    std::vector<frame_sample> delay_ring_;
    std::size_t delay_pos_ = 0;
    std::size_t delay_count_ = 0;

    float target_gain_ = 1.0f;
    float duck_envelope_ = 1.0f;
    std::size_t out_index_ = 0;
    std::vector<mute_span> mutes_;
};

// --- CLI WAV probing & streaming mix ---

struct wav_header_info {
    std::filesystem::path file_path;
    std::uint16_t channels = 0;
    std::streamoff data_offset = 0;
    std::size_t start_frame = 0;
    std::size_t frame_count = 0;
};

std::optional<wav_header_info> probe_pcm48_wav(const std::filesystem::path& file_path,
                                               double source_start,
                                               double duration) {
    if (to_lower(filesystem::utf8(file_path.extension())) != ".wav") return std::nullopt;

    std::error_code error;
    std::uintmax_t file_size = std::filesystem::file_size(file_path, error);
    if (error || file_size < 44) return std::nullopt;

    std::ifstream stream(file_path, std::ios::binary);
    char riff_header[12]{};
    if (!stream.read(riff_header, 12) ||
        std::memcmp(riff_header, "RIFF", 4) != 0 ||
        std::memcmp(riff_header + 8, "WAVE", 4) != 0) {
        return std::nullopt;
    }

    std::uint16_t audio_format = 0;
    std::uint16_t channels = 0;
    std::uint16_t bits_per_sample = 0;
    std::uint32_t rate = 0;
    bool found_format = false;
    bool found_data = false;
    std::streamoff data_offset = 0;
    std::uint64_t data_size = 0;

    for (char chunk[8]{}; stream.read(chunk, 8);) {
        std::uint32_t chunk_size = read_le<std::uint32_t>(chunk + 4);
        std::streampos pos = stream.tellg();
        if (pos < 0 || std::uint64_t(pos) + chunk_size > file_size) break;

        if (std::memcmp(chunk, "fmt ", 4) == 0 && chunk_size >= 16) {
            std::vector<std::uint8_t> payload(chunk_size);
            if (!stream.read(reinterpret_cast<char*>(payload.data()), std::streamsize(chunk_size))) break;
            audio_format = read_le<std::uint16_t>(payload.data() + 0);
            channels = read_le<std::uint16_t>(payload.data() + 2);
            rate = read_le<std::uint32_t>(payload.data() + 4);
            bits_per_sample = read_le<std::uint16_t>(payload.data() + 14);
            found_format = true;
            if (chunk_size & 1) stream.seekg(1, std::ios::cur);
        } else if (std::memcmp(chunk, "data", 4) == 0) {
            data_offset = static_cast<std::streamoff>(pos);
            data_size = chunk_size;
            found_data = true;
            stream.seekg(std::streamoff(chunk_size + (chunk_size & 1)), std::ios::cur);
        } else {
            stream.seekg(std::streamoff(chunk_size + (chunk_size & 1)), std::ios::cur);
        }

        if (found_format && found_data) break;
    }

    if (!found_format || !found_data || audio_format != 1 || bits_per_sample != 16 ||
        rate != sample_rate_hz || (channels != 1 && channels != 2) || data_size == 0) {
        return std::nullopt;
    }

    std::size_t bytes_per_frame = std::size_t(channels) * 2;
    std::size_t total_frames = std::size_t(data_size / bytes_per_frame);
    std::size_t start_frame = std::size_t(std::max(0.0, source_start) * sample_rate);
    std::size_t wanted_frames = 0;
    if (start_frame < total_frames) {
        wanted_frames = duration > 0.0
            ? std::min(total_frames - start_frame, std::size_t(duration * sample_rate))
            : (total_frames - start_frame);
    }

    return wav_header_info{file_path, channels, data_offset, start_frame, wanted_frames};
}

result<std::vector<float>> decode_pcm_48k_ffmpeg(std::string_view path,
                                                 double source_start,
                                                 double duration) {
    std::vector<std::string> cmd = {"ffmpeg", "-v", "error", "-nostdin"};
    if (source_start > 0.0) cmd.insert(cmd.end(), {"-ss", format_number(source_start)});
    cmd.insert(cmd.end(), {"-i", std::string(path)});
    if (duration > 0.0) cmd.insert(cmd.end(), {"-t", format_number(duration)});
    cmd.insert(cmd.end(), {"-vn", "-f", "f32le", "-ac", "2", "-ar", "48000", "pipe:1"});

    auto raw_bytes = capture_bytes(cmd);
    if (!raw_bytes) return fail("Audio decode failed '{}': {}", path, raw_bytes.error());

    std::size_t sample_count = (raw_bytes->size() / 8) * 2;
    std::vector<float> output(sample_count);
    for (std::size_t i = 0; i < sample_count; ++i) {
        output[i] = read_le<float>(raw_bytes->data() + i * sizeof(float));
    }
    return output;
}

export status mix_audio(const mix_spec& spec, const std::filesystem::path& output_wav, int workers = 4) {
    struct decode_job {
        std::string path;
        double source_start = 0.0;
        double duration = 0.0;
    };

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
        p.dest_start = std::size_t(std::max(0.0, c.timeline_start) * sample_rate);
        p.fade_in_frames = std::size_t(std::max(0.0, c.fade_in) * sample_rate);
        p.fade_out_frames = std::size_t(std::max(0.0, c.fade_out) * sample_rate);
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
    auto decode_st = parallel_for(unique_jobs.size(), std::max(1, workers), [&](std::size_t idx) -> status {
        const auto& job = unique_jobs[idx];
        auto samples = decode_pcm_48k_ffmpeg(job.path, job.source_start, job.duration);
        if (!samples) return fail(std::move(samples.error()));
        decoded[idx] = std::move(*samples);
        return {};
    });
    if (!decode_st) return decode_st;

    std::size_t total_frames = std::size_t(std::max(0.0, spec.duration) * sample_rate);
    for (auto& p : clips) {
        if (!p.wav) p.copy_frames = decoded[p.decoded_index].size() / 2;
        if (total_frames == 0 && p.copy_frames > 0) {
            total_frames = std::max(total_frames, p.dest_start + p.copy_frames);
        }
    }
    if (total_frames == 0) total_frames = 4800;

    for (auto& p : clips) {
        if (p.dest_start >= total_frames) p.copy_frames = 0;
        else p.copy_frames = std::min(p.copy_frames, total_frames - p.dest_start);
    }

    std::uint64_t data_bytes_64 = std::uint64_t(total_frames) * 4ULL;
    if (data_bytes_64 > max_wav_data_bytes) {
        return fail("Mixed WAV exceeds 4 GB RIFF limit: {}", filesystem::utf8(output_wav));
    }

    std::error_code error;
    if (output_wav.has_parent_path()) std::filesystem::create_directories(output_wav.parent_path(), error);

    auto staging = temp_path(output_wav);
    {
        std::ofstream out(staging, std::ios::binary | std::ios::trunc);
        if (!out) return fail("Write WAV failed: {}", filesystem::utf8(output_wav));

        std::uint32_t data_bytes = static_cast<std::uint32_t>(data_bytes_64);
        char header[44]{};
        std::memcpy(header + 0, "RIFF", 4);
        write_le<std::uint32_t>(header + 4, 36 + data_bytes);
        std::memcpy(header + 8, "WAVEfmt ", 8);
        write_le<std::uint32_t>(header + 16, 16);
        write_le<std::uint16_t>(header + 20, 1);
        write_le<std::uint16_t>(header + 22, 2);
        write_le<std::uint32_t>(header + 24, sample_rate_hz);
        write_le<std::uint32_t>(header + 28, sample_rate_hz * 4);
        write_le<std::uint16_t>(header + 32, 4);
        write_le<std::uint16_t>(header + 34, 16);
        std::memcpy(header + 36, "data", 4);
        write_le<std::uint32_t>(header + 40, data_bytes);
        out.write(header, sizeof(header));

        mixer_params params{
            spec.duck_db, spec.threshold_db, spec.attack_ms, spec.release_ms,
            spec.ceiling_db, spec.rms_ms, spec.lookahead_ms
        };
        audio_mixer mixer(params, spec.mutes, total_frames);

        std::array<std::vector<float>, 3> bus_buf;
        for (auto& b : bus_buf) b.resize(stream_block_frames * 2);
        std::vector<std::int16_t> wav_scratch;
        std::vector<std::int16_t> pcm_out;
        std::vector<char> pcm_bytes;

        auto write_pcm = [&](const std::vector<std::int16_t>& pcm) {
            if (pcm.empty()) return;
            if constexpr (std::endian::native == std::endian::little) {
                out.write(reinterpret_cast<const char*>(pcm.data()), std::streamsize(pcm.size() * sizeof(std::int16_t)));
            } else {
                pcm_bytes.resize(pcm.size() * 2);
                for (std::size_t i = 0; i < pcm.size(); ++i) write_le(pcm_bytes.data() + i * 2, pcm[i]);
                out.write(pcm_bytes.data(), std::streamsize(pcm_bytes.size()));
            }
        };

        for (std::size_t block_start = 0; block_start < total_frames; block_start += stream_block_frames) {
            std::size_t block_len = std::min(stream_block_frames, total_frames - block_start);
            std::size_t block_end = block_start + block_len;
            for (auto& b : bus_buf) std::fill_n(b.begin(), block_len * 2, 0.0f);

            for (auto& p : clips) {
                if (p.copy_frames == 0) continue;
                std::size_t clip_end = p.dest_start + p.copy_frames;
                if (block_start >= clip_end) {
                    if (p.stream.is_open()) p.stream.close();
                    continue;
                }
                if (block_end <= p.dest_start) continue;

                std::size_t ov_start = std::max(block_start, p.dest_start);
                std::size_t ov_end = std::min(block_end, clip_end);
                std::size_t count = ov_end - ov_start;
                std::size_t k0 = ov_start - p.dest_start;
                std::size_t dst0 = ov_start - block_start;
                float* target = bus_buf[p.bus_idx].data();

                auto envelope_scale = [&](std::size_t k) noexcept {
                    float env = 1.0f;
                    if (p.fade_in_frames > 0 && k < p.fade_in_frames) {
                        env *= float(k) / float(p.fade_in_frames);
                    }
                    if (p.fade_out_frames > 0 && k + p.fade_out_frames > p.copy_frames) {
                        env *= float(p.copy_frames - k) / float(p.fade_out_frames);
                    }
                    return p.linear_gain * env;
                };

                if (p.wav) {
                    const auto& w = *p.wav;
                    std::size_t bytes_per_frame = std::size_t(w.channels) * 2;
                    if (!p.stream.is_open()) {
                        p.stream.open(w.file_path, std::ios::binary);
                        if (!p.stream) {
                            out.close();
                            std::filesystem::remove(staging, error);
                            return fail("Read WAV failed: {}", filesystem::utf8(w.file_path));
                        }
                        p.stream.seekg(w.data_offset + std::streamoff((w.start_frame + k0) * bytes_per_frame));
                        p.stream_pos = k0;
                    } else if (p.stream_pos != k0) {
                        p.stream.seekg(w.data_offset + std::streamoff((w.start_frame + k0) * bytes_per_frame));
                        p.stream_pos = k0;
                    }

                    wav_scratch.resize(count * w.channels);
                    if (!p.stream.read(reinterpret_cast<char*>(wav_scratch.data()),
                                       std::streamsize(count * bytes_per_frame))) {
                        out.close();
                        std::filesystem::remove(staging, error);
                        return fail("Read WAV failed: {}", filesystem::utf8(w.file_path));
                    }
                    p.stream_pos += count;

                    const char* raw_ptr = reinterpret_cast<const char*>(wav_scratch.data());
                    for (std::size_t i = 0; i < count; ++i) {
                        float scale = envelope_scale(k0 + i) / 32768.0f;
                        std::int16_t s0 = read_le<std::int16_t>(raw_ptr + (w.channels == 2 ? i * 4 : i * 2));
                        std::int16_t s1 = (w.channels == 2) ? read_le<std::int16_t>(raw_ptr + i * 4 + 2) : s0;
                        target[(dst0 + i) * 2] += float(s0) * scale;
                        target[(dst0 + i) * 2 + 1] += float(s1) * scale;
                    }
                    if (ov_end >= clip_end) p.stream.close();
                } else {
                    const float* src = decoded[p.decoded_index].data();
                    for (std::size_t i = 0; i < count; ++i) {
                        float scale = envelope_scale(k0 + i);
                        target[(dst0 + i) * 2] += src[(k0 + i) * 2] * scale;
                        target[(dst0 + i) * 2 + 1] += src[(k0 + i) * 2 + 1] * scale;
                    }
                }
            }

            mixer.process_block(
                std::span<const float>(bus_buf[0].data(), block_len * 2),
                std::span<const float>(bus_buf[1].data(), block_len * 2),
                std::span<const float>(bus_buf[2].data(), block_len * 2),
                block_len,
                pcm_out);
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
