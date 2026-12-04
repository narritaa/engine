export module media.audio;

import std;
import core.text;
import core.system;

export enum class AudioBus {
    Dialogue = 0,
    Music = 1,
    Effects = 2
};

export struct AudioClip {
    AudioBus bus = AudioBus::Music;
    std::string path;
    double timeline_start = 0.0;
    double source_start = 0.0;
    double duration = 0.0;
    double gain_db = 0.0;
    double fade_in = 0.0;
    double fade_out = 0.0;
};

export struct MuteRegion {
    double start = 0.0;
    double end = 0.0;
    double ramp_ms = 40.0;
};

export struct MixSpec {
    double duration = 0.0;
    double duck_db = -11.5;
    double threshold_db = -34.0;
    double attack_ms = 50.0;
    double release_ms = 340.0;
    double ceiling_db = -1.0;
    double rms_ms = 30.0;
    double lookahead_ms = 25.0;
    std::vector<AudioClip> clips;
    std::vector<MuteRegion> mutes;
};

constexpr double SampleRate = 48000.0;
constexpr std::uint32_t SampleRateHz = 48000;
constexpr std::uint64_t MaxWavDataBytes = 0xFFFFFF00ULL;

std::optional<std::vector<float>> try_read_pcm48_wav(const std::filesystem::path& path,
                                                     double source_start,
                                                     double duration) {
    if (to_lower(to_utf8(path.extension())) != ".wav") return std::nullopt;

    std::error_code error;
    std::uintmax_t file_size = std::filesystem::file_size(path, error);
    if (error || file_size < 44) return std::nullopt;

    std::ifstream stream(path, std::ios::binary);
    char riff_header[12]{};
    if (!stream.read(riff_header, 12) ||
        std::memcmp(riff_header, "RIFF", 4) != 0 ||
        std::memcmp(riff_header + 8, "WAVE", 4) != 0) {
        return std::nullopt;
    }

    std::uint16_t audio_format = 0;
    std::uint16_t channels = 0;
    std::uint16_t bits_per_sample = 0;
    std::uint32_t sample_rate = 0;
    bool found_format = false;
    bool found_data = false;
    std::streampos data_offset = 0;
    std::uint64_t data_size = 0;

    for (char chunk_header[8]{}; stream.read(chunk_header, 8);) {
        std::uint32_t chunk_size = 0;
        std::memcpy(&chunk_size, chunk_header + 4, 4);
        std::streampos current_pos = stream.tellg();
        if (current_pos < 0 || std::uint64_t(current_pos) + chunk_size > file_size) break;

        if (std::memcmp(chunk_header, "fmt ", 4) == 0 && chunk_size >= 16) {
            std::vector<std::uint8_t> payload(chunk_size);
            if (!stream.read(reinterpret_cast<char*>(payload.data()), std::streamsize(chunk_size))) break;
            std::memcpy(&audio_format, payload.data() + 0, 2);
            std::memcpy(&channels, payload.data() + 2, 2);
            std::memcpy(&sample_rate, payload.data() + 4, 4);
            std::memcpy(&bits_per_sample, payload.data() + 14, 2);
            found_format = true;
            if (chunk_size & 1) stream.seekg(1, std::ios::cur);
        } else if (std::memcmp(chunk_header, "data", 4) == 0) {
            data_offset = current_pos;
            data_size = chunk_size;
            found_data = true;
            stream.seekg(std::streamoff(chunk_size + (chunk_size & 1)), std::ios::cur);
        } else {
            stream.seekg(std::streamoff(chunk_size + (chunk_size & 1)), std::ios::cur);
        }

        if (found_format && found_data) break;
    }

    if (!found_format || !found_data || audio_format != 1 || bits_per_sample != 16 ||
        sample_rate != SampleRateHz || (channels != 1 && channels != 2) || data_size == 0) {
        return std::nullopt;
    }

    std::size_t bytes_per_frame = std::size_t(channels) * 2;
    std::size_t total_frames = std::size_t(data_size / bytes_per_frame);
    std::size_t start_frame = std::size_t(std::max(0.0, source_start) * SampleRate);
    std::size_t wanted_frames = 0;
    if (start_frame < total_frames) {
        wanted_frames = duration > 0.0
            ? std::min(total_frames - start_frame, std::size_t(duration * SampleRate))
            : (total_frames - start_frame);
    }

    std::vector<float> output(wanted_frames * 2, 0.0f);
    if (wanted_frames == 0) return output;

    std::vector<std::int16_t> raw_samples(wanted_frames * channels);
    stream.clear();
    stream.seekg(data_offset + std::streamoff(start_frame * bytes_per_frame));
    if (!stream.read(reinterpret_cast<char*>(raw_samples.data()),
                     std::streamsize(wanted_frames * bytes_per_frame))) {
        return std::nullopt;
    }

    for (std::size_t i = 0; i < wanted_frames; ++i) {
        output[i * 2] = raw_samples[channels == 2 ? i * 2 : i] / 32768.0f;
        output[i * 2 + 1] = raw_samples[channels == 2 ? i * 2 + 1 : i] / 32768.0f;
    }
    return output;
}

Result<std::vector<float>> load_pcm_48k(std::string_view path,
                                               double source_start,
                                               double duration) {
    if (auto direct = try_read_pcm48_wav(to_path(path), source_start, duration)) {
        return std::move(*direct);
    }

    std::vector<std::string> command = {"ffmpeg", "-v", "error", "-nostdin"};
    if (source_start > 0.0) command.insert(command.end(), {"-ss", format_number(source_start)});
    command.insert(command.end(), {"-i", std::string(path)});
    if (duration > 0.0) command.insert(command.end(), {"-t", format_number(duration)});
    command.insert(command.end(), {"-vn", "-f", "f32le", "-ac", "2", "-ar", "48000", "pipe:1"});

    auto raw_bytes = capture_bytes(command);
    if (!raw_bytes) return fail(std::format("Audio decode failed '{}': {}", path, raw_bytes.error()));

    std::size_t sample_count = (raw_bytes->size() / 8) * 2;
    std::vector<float> output(sample_count);
    if (sample_count > 0) {
        std::memcpy(output.data(), raw_bytes->data(), sample_count * sizeof(float));
    }
    return output;
}

export Status mix_audio(const MixSpec& spec, const std::filesystem::path& output_wav) {
    std::size_t total_frames = std::size_t(std::max(0.0, spec.duration) * SampleRate);
    std::array<std::vector<float>, 3> stems;

    auto mix_clip_into_stem = [&](const AudioClip& clip,
                                  const std::vector<float>& samples,
                                  std::vector<float>& target_stem) {
        std::size_t frame_count = samples.size() / 2;
        std::size_t dest_frame = std::size_t(std::max(0.0, clip.timeline_start) * SampleRate);
        if (frame_count == 0 || dest_frame >= total_frames) return;

        std::size_t copy_frames = std::min(frame_count, total_frames - dest_frame);
        std::size_t fade_in_frames = std::size_t(std::max(0.0, clip.fade_in) * SampleRate);
        std::size_t fade_out_frames = std::size_t(std::max(0.0, clip.fade_out) * SampleRate);
        float linear_gain = float(std::pow(10.0, clip.gain_db / 20.0));

        for (std::size_t k = 0; k < copy_frames; ++k) {
            float envelope = 1.0f;
            if (fade_in_frames > 0 && k < fade_in_frames) {
                envelope *= float(k) / float(fade_in_frames);
            }
            if (fade_out_frames > 0 && k + fade_out_frames > copy_frames) {
                envelope *= float(copy_frames - k) / float(fade_out_frames);
            }
            float scale = linear_gain * envelope;
            target_stem[(dest_frame + k) * 2] += samples[k * 2] * scale;
            target_stem[(dest_frame + k) * 2 + 1] += samples[k * 2 + 1] * scale;
        }
    };

    if (total_frames > 0) {
        for (auto& stem : stems) stem.assign(total_frames * 2, 0.0f);
        std::array<std::mutex, 3> bus_mutexes;
        auto decode_status = parallel_for(spec.clips.size(), 4, [&](std::size_t index) -> Status {
            const auto& clip = spec.clips[index];
            auto samples = load_pcm_48k(clip.path, clip.source_start, clip.duration);
            if (!samples) return fail(std::move(samples.error()));
            std::size_t bus_idx = std::size_t(std::clamp(int(clip.bus), 0, 2));
            std::lock_guard lock(bus_mutexes[bus_idx]);
            mix_clip_into_stem(clip, *samples, stems[bus_idx]);
            return {};
        });
        if (!decode_status) return decode_status;
    } else {
        std::vector<std::vector<float>> decoded(spec.clips.size());
        auto decode_status = parallel_for(spec.clips.size(), 4, [&](std::size_t index) -> Status {
            const auto& clip = spec.clips[index];
            auto samples = load_pcm_48k(clip.path, clip.source_start, clip.duration);
            if (!samples) return fail(std::move(samples.error()));
            decoded[index] = std::move(*samples);
            return {};
        });
        if (!decode_status) return decode_status;

        for (std::size_t i = 0; i < spec.clips.size(); ++i) {
            std::size_t clip_end = std::size_t(std::max(0.0, spec.clips[i].timeline_start) * SampleRate) +
                                   decoded[i].size() / 2;
            total_frames = std::max(total_frames, clip_end);
        }
        if (total_frames == 0) total_frames = 4800;

        for (auto& stem : stems) stem.assign(total_frames * 2, 0.0f);
        for (std::size_t i = 0; i < spec.clips.size(); ++i) {
            const auto& clip = spec.clips[i];
            std::vector<float> samples = std::move(decoded[i]);
            std::size_t bus_idx = std::size_t(std::clamp(int(clip.bus), 0, 2));
            mix_clip_into_stem(clip, samples, stems[bus_idx]);
        }
    }

    std::vector<float> mute_envelope(total_frames, 1.0f);
    double max_seconds = double(total_frames) / SampleRate;
    constexpr float Pi = std::numbers::pi_v<float>;

    for (const auto& mute : spec.mutes) {
        std::size_t start_frame = std::size_t(std::clamp(mute.start, 0.0, max_seconds) * SampleRate);
        std::size_t end_frame = std::size_t(std::clamp(mute.end, 0.0, max_seconds) * SampleRate);
        if (start_frame >= total_frames || end_frame <= start_frame) continue;

        std::size_t ramp_frames = std::min(
            std::size_t(std::max(1.0, mute.ramp_ms * 0.001 * SampleRate)),
            (end_frame - start_frame) / 2);

        for (std::size_t k = 0; k < ramp_frames; ++k) {
            float factor = 0.5f * (1.0f + std::cos(Pi * float(k) / float(ramp_frames)));
            mute_envelope[start_frame + k] = std::min(mute_envelope[start_frame + k], factor);
        }
        for (std::size_t k = start_frame + ramp_frames; k + ramp_frames < end_frame; ++k) {
            mute_envelope[k] = 0.0f;
        }
        for (std::size_t k = 0; k < ramp_frames; ++k) {
            float factor = 0.5f * (1.0f - std::cos(Pi * float(k) / float(ramp_frames)));
            mute_envelope[end_frame - ramp_frames + k] =
                std::min(mute_envelope[end_frame - ramp_frames + k], factor);
        }
    }

    const float duck_linear = float(std::pow(10.0, spec.duck_db / 20.0));
    const float attack_coefficient = float(std::exp(-1.0 / (std::max(1.0, spec.attack_ms) * 0.001 * SampleRate)));
    const float release_coefficient = float(std::exp(-1.0 / (std::max(1.0, spec.release_ms) * 0.001 * SampleRate)));
    const float ceiling = float(std::pow(10.0, spec.ceiling_db / 20.0));
    const float knee_start = ceiling * 0.78f;
    const float knee_headroom = std::max(1e-5f, ceiling - knee_start);

    auto soft_limit = [&](float sample) {
        float magnitude = std::abs(sample);
        if (magnitude <= knee_start) return sample;
        return std::copysign(knee_start + knee_headroom * std::tanh((magnitude - knee_start) / knee_headroom), sample);
    };

    auto dialogue_power = [&](std::size_t frame) {
        if (frame >= total_frames) return 0.0;
        double left = stems[0][frame * 2];
        double right = stems[0][frame * 2 + 1];
        return 0.5 * (left * left + right * right);
    };

    const std::size_t rms_window_frames = std::max<std::size_t>(
        1, std::size_t(std::llround(std::max(1.0, spec.rms_ms) * 0.001 * SampleRate)));
    const std::size_t lookahead_frames = std::size_t(
        std::llround(std::max(0.0, spec.lookahead_ms) * 0.001 * SampleRate));

    std::vector<std::int16_t> pcm(total_frames * 2);
    double rolling_power = 0.0;
    float duck_envelope = 1.0f;
    std::size_t cur_lo = 0;
    std::size_t cur_hi = 0;

    for (std::size_t i = 0; i < total_frames; ++i) {
        std::size_t next_hi = std::min(total_frames, i + lookahead_frames + 1);
        std::size_t next_lo = (i + lookahead_frames + 1 > rms_window_frames)
            ? (i + lookahead_frames + 1 - rms_window_frames)
            : 0;
        next_lo = std::min(next_lo, total_frames);

        if ((i & 0xFFFF) == 0) {
            rolling_power = 0.0;
            for (std::size_t k = next_lo; k < next_hi; ++k) {
                rolling_power += dialogue_power(k);
            }
            cur_lo = next_lo;
            cur_hi = next_hi;
        } else {
            while (cur_hi < next_hi) rolling_power += dialogue_power(cur_hi++);
            while (cur_lo < next_lo) rolling_power = std::max(0.0, rolling_power - dialogue_power(cur_lo++));
        }

        double rms_db = 20.0 * std::log10(std::sqrt(rolling_power / double(rms_window_frames) + 1e-12));
        double blend = std::clamp((rms_db - (spec.threshold_db - 4.0)) / 8.0, 0.0, 1.0);
        float target_gain = 1.0f + float(blend) * (duck_linear - 1.0f);
        float coefficient = target_gain < duck_envelope ? attack_coefficient : release_coefficient;
        duck_envelope = coefficient * duck_envelope + (1.0f - coefficient) * target_gain;
        float music_gain = duck_envelope * mute_envelope[i];

        for (int channel = 0; channel < 2; ++channel) {
            float mixed = stems[0][i * 2 + channel] +
                          stems[1][i * 2 + channel] * music_gain +
                          stems[2][i * 2 + channel];
            float limited = std::clamp(soft_limit(mixed), -1.0f, 1.0f);
            pcm[i * 2 + channel] = std::int16_t(std::clamp(int(std::lround(limited * 32767.0f)), -32768, 32767));
        }
    }

    std::uint64_t data_bytes_64 = std::uint64_t(pcm.size()) * 2ULL;
    if (data_bytes_64 > MaxWavDataBytes) {
        return fail("Mixed WAV exceeds 4 GB RIFF limit: " + to_utf8(output_wav));
    }

    std::error_code error;
    if (output_wav.has_parent_path()) std::filesystem::create_directories(output_wav.parent_path(), error);

    auto temp_path = output_wav;
    temp_path += ".tmp";
    {
        std::ofstream stream(temp_path, std::ios::binary | std::ios::trunc);
        if (!stream) return fail("Write WAV failed: " + to_utf8(output_wav));

        std::uint32_t data_bytes = std::uint32_t(data_bytes_64);
        std::uint32_t riff_size = 36 + data_bytes;
        std::uint32_t format_size = 16;
        std::uint32_t sample_rate = SampleRateHz;
        std::uint32_t byte_rate = sample_rate * 4;
        std::uint16_t pcm_format = 1;
        std::uint16_t channels = 2;
        std::uint16_t block_align = 4;
        std::uint16_t bits_per_sample = 16;

        stream.write("RIFF", 4);
        stream.write(reinterpret_cast<const char*>(&riff_size), 4);
        stream.write("WAVEfmt ", 8);
        stream.write(reinterpret_cast<const char*>(&format_size), 4);
        stream.write(reinterpret_cast<const char*>(&pcm_format), 2);
        stream.write(reinterpret_cast<const char*>(&channels), 2);
        stream.write(reinterpret_cast<const char*>(&sample_rate), 4);
        stream.write(reinterpret_cast<const char*>(&byte_rate), 4);
        stream.write(reinterpret_cast<const char*>(&block_align), 2);
        stream.write(reinterpret_cast<const char*>(&bits_per_sample), 2);
        stream.write("data", 4);
        stream.write(reinterpret_cast<const char*>(&data_bytes), 4);
        stream.write(reinterpret_cast<const char*>(pcm.data()), std::streamsize(data_bytes));
        stream.flush();

        if (!stream.good()) {
            stream.close();
            std::filesystem::remove(temp_path, error);
            return fail("Flush WAV failed: " + to_utf8(output_wav));
        }
    }
    return replace_file(temp_path, output_wav);
}