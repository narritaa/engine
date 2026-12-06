export module core.audio;

import std;
import core.text;
import core.defaults;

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
    ducking duck;
    std::vector<audio_clip> clips;
    std::vector<mute_region> mutes;
};

static constexpr double audio_sample_rate = 48000.0;
static constexpr std::size_t rms_control_stride = 16;

// Sans-I/O streaming DSP mixer (shared between Native WAV streaming and WebCodecs AudioEncoder).
export class audio_mixer {
public:
    explicit audio_mixer(const ducking& settings,
                         std::span<const mute_region> mutes = {},
                         std::size_t max_frames = std::numeric_limits<std::size_t>::max()) {
        duck_linear_ = float(std::pow(10.0, settings.depth / 20.0));
        threshold_low_ = settings.threshold - 4.0;
        attack_coeff_ = float(std::exp(-1.0 / (std::max(1.0, settings.attack) * 0.001 * audio_sample_rate)));
        release_coeff_ = float(std::exp(-1.0 / (std::max(1.0, settings.release) * 0.001 * audio_sample_rate)));
        ceiling_ = float(std::pow(10.0, settings.ceiling / 20.0));
        knee_start_ = ceiling_ * 0.78f;
        knee_headroom_ = std::max(1e-5f, ceiling_ - knee_start_);

        rms_window_ = std::max<std::size_t>(
            1, std::size_t(std::llround(std::max(1.0, settings.rms_window) * 0.001 * audio_sample_rate)));
        lookahead_ = std::size_t(
            std::llround(std::max(0.0, settings.lookahead) * 0.001 * audio_sample_rate));

        rms_ring_.assign(rms_window_, 0.0);
        delay_ring_.resize(lookahead_);

        double max_seconds = max_frames == std::numeric_limits<std::size_t>::max()
            ? 1e12
            : double(max_frames) / audio_sample_rate;
        mutes_.reserve(mutes.size());
        for (const auto& m : mutes) {
            std::size_t s = std::size_t(std::clamp(m.start, 0.0, max_seconds) * audio_sample_rate);
            std::size_t e = std::size_t(std::clamp(m.end, 0.0, max_seconds) * audio_sample_rate);
            if (e <= s) continue;
            std::size_t ramp = std::min(
                std::size_t(std::max(1.0, m.ramp_ms * 0.001 * audio_sample_rate)),
                (e - s) / 2);
            mutes_.push_back({s, e, ramp});
        }
    }

    std::size_t lookahead_frames() const noexcept { return lookahead_; }

    void process_block(std::span<const float> dialogue,
                       std::span<const float> music,
                       std::span<const float> effects,
                       std::size_t frame_count,
                       std::vector<std::int16_t>& out_pcm) {
        out_pcm.clear();
        out_pcm.reserve(frame_count * 2);
        run_block(dialogue, music, effects, frame_count, [&](float l, float r) {
            out_pcm.push_back(static_cast<std::int16_t>(std::clamp(int(std::lround(l * 32767.0f)), -32768, 32767)));
            out_pcm.push_back(static_cast<std::int16_t>(std::clamp(int(std::lround(r * 32767.0f)), -32768, 32767)));
        });
    }

    void process_block_f32(std::span<const float> dialogue,
                           std::span<const float> music,
                           std::span<const float> effects,
                           std::size_t frame_count,
                           std::vector<float>& out_f32) {
        out_f32.clear();
        out_f32.reserve(frame_count * 2);
        run_block(dialogue, music, effects, frame_count, [&](float l, float r) {
            out_f32.push_back(l);
            out_f32.push_back(r);
        });
    }

    void flush(std::vector<std::int16_t>& out_pcm) {
        out_pcm.clear();
        out_pcm.reserve(delay_count_ * 2);
        run_flush([&](float l, float r) {
            out_pcm.push_back(static_cast<std::int16_t>(std::clamp(int(std::lround(l * 32767.0f)), -32768, 32767)));
            out_pcm.push_back(static_cast<std::int16_t>(std::clamp(int(std::lround(r * 32767.0f)), -32768, 32767)));
        });
    }

    void flush_f32(std::vector<float>& out_f32) {
        out_f32.clear();
        out_f32.reserve(delay_count_ * 2);
        run_flush([&](float l, float r) {
            out_f32.push_back(l);
            out_f32.push_back(r);
        });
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

    template <class Sink>
    void run_block(std::span<const float> dialogue,
                   std::span<const float> music,
                   std::span<const float> effects,
                   std::size_t frame_count,
                   Sink&& sink) {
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
                emit_frame(cur, sink);
            } else if (delay_count_ < lookahead_) {
                delay_ring_[delay_pos_] = cur;
                delay_pos_ = (delay_pos_ + 1) % lookahead_;
                ++delay_count_;
            } else {
                frame_sample delayed = delay_ring_[delay_pos_];
                delay_ring_[delay_pos_] = cur;
                delay_pos_ = (delay_pos_ + 1) % lookahead_;
                emit_frame(delayed, sink);
            }
        }
    }

    template <class Sink>
    void run_flush(Sink&& sink) {
        if (delay_count_ == 0) return;
        std::size_t read_pos = (delay_count_ < lookahead_) ? 0 : delay_pos_;
        for (std::size_t z = delay_count_; z < lookahead_; ++z) push_rms(0.0);
        for (std::size_t n = 0; n < delay_count_; ++n) {
            push_rms(0.0);
            emit_frame(delay_ring_[read_pos], sink);
            read_pos = (read_pos + 1) % lookahead_;
        }
        delay_count_ = 0;
        delay_pos_ = 0;
    }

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
                gain = std::min(gain, 0.5f * (1.0f + std::cos(pi * float(frame - m.start) / float(m.ramp))));
            } else if (m.ramp > 0 && frame + m.ramp >= m.end) {
                gain = std::min(gain, 0.5f * (1.0f - std::cos(pi * float(frame - (m.end - m.ramp)) / float(m.ramp))));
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

    template <class Sink>
    void emit_frame(const frame_sample& s, Sink&& sink) noexcept {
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
        sink(left, right);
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
