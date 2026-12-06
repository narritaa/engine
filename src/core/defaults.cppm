export module core.defaults;

import std;
import core.text;

export struct unsharp {
    bool enabled = true;
    int luma_x = 5;
    int luma_y = 5;
    double luma_amount = 0.4;
    int chroma_x = 3;
    int chroma_y = 3;
    double chroma_amount = 0.0;
};

export struct video_defaults {
    int fps = 30;
    std::string scale_low = "fast_bilinear";
    std::string scale_high = "lanczos";
    unsharp sharpen;
    bool speed_blur = true;
    double speed_blur_threshold = 2.5;
};

export struct gimbal_settings {
    int radius = 55;
    double max_shift = 170.0;
    double max_angle = 0.08;
    double strength = 1.0;
    double zoom = 14.0;

    std::string cache_key() const {
        return std::format("{}|{}|{}|{}|{}",
                           radius,
                           format_number(max_shift, 1),
                           format_number(max_angle, 3),
                           format_number(strength, 2),
                           format_number(zoom, 1));
    }
};

export struct vidstab_settings {
    int shakiness = 10;
    int accuracy = 15;
    int step_size = 6;
    std::string interpolation = "bicubic";
    std::string crop = "black";
    double margin = 0.8;
    double padding = 1.0;
};

export struct encode_tier {
    std::string codec;
    std::string preset;
    std::string audio_bitrate;
    int crf = 24;
    bool stabilize = true;
    bool loudnorm = false;
};

export struct qsv_bitrate {
    double final_mbps = 12.0;
    double intermediate_mbps = 22.0;
    int final_max_mbps = 28;
    int intermediate_max_mbps = 45;
};

export struct thread_limits {
    int workers_x264 = 4;
    int workers_qsv = 2;
    int card = 2;
    int clip = 3;
    int detect = 4;
    int final_pass = 6;
};

export struct encode_defaults {
    std::string default_resolution = "360p";
    encode_tier low{"x264", "ultrafast", "96k", 30, false, false};
    encode_tier medium{"x264", "ultrafast", "128k", 24, true, false};
    encode_tier high{"qsv", "medium", "192k", 19, true, true};
    qsv_bitrate qsv;
    int intermediate_crf_delta = 4;
    int intermediate_crf_min = 14;
    thread_limits threads;
};

export struct denoiser {
    double reduction = 10.0;    // dB
    double noise_floor = -28.0; // dB
};

export struct compressor {
    double threshold = -20.0;   // dB
    double ratio = 3.0;
    double attack = 10.0;       // ms
    double release = 150.0;     // ms
    double makeup = 2.5;        // dB
};

export struct voice_polish {
    bool enabled = true;
    double highpass = 85.0;     // Hz
    denoiser denoise;
    compressor compress;
};

export struct loudness {
    double integrated = -14.0;  // LUFS
    double true_peak = -1.5;    // dBTP
    double range = 9.0;         // LU
};

export struct ducking {
    double depth = -11.5;       // dB
    double threshold = -34.0;   // dB
    double ceiling = -1.0;      // dB
    double attack = 50.0;       // ms
    double release = 340.0;     // ms
    double rms_window = 30.0;   // ms
    double lookahead = 25.0;    // ms
};

export struct audio_defaults {
    voice_polish polish;
    loudness loudnorm;
    ducking duck;
    double fast_speed_threshold = 1.5;
    double fast_gain = -24.0;   // dB
};

export struct journal_frame {
    std::string background = "#181B19";
    std::string border = "#D8D1C2";
    int height = 980;
    int offset_x = 180;
};

export struct blur_frame {
    std::string border = "#2E3238";
    int width = 760;
    int radius = 4;
    int power = 2;
    double brightness = -0.22;
    double saturation = 0.45;
    double contrast = 0.88;
};

export struct typography {
    std::string font = "sans-serif";
    int subtitle_landscape = 44;
    int subtitle_portrait = 40;
    double subtitle_y_landscape = 91.0;
    double subtitle_y_portrait = 80.0;
    int note_size = 36;
    std::string note_color = "#F2ECD9";
    int clock_landscape = 36;
    int clock_portrait = 34;
    double clock_duration = 3.5;
    int card_landscape = 76;
    int card_portrait = 68;
    std::string card_background = "#181B19";
};

export struct layout_defaults {
    journal_frame journal;
    blur_frame blur;
    typography style;
};

export struct preview_nudge {
    int radius = 25;
    double sigma_squared = 200.0;
    double shift_step = 8.0;
    double angle_step = 0.006;
};

export struct preview_defaults {
    std::string backend = "auto";
    int resolution = 360;
    int max_memory_mb = 1536;
    int width_landscape = 960;
    int width_portrait = 500;
    int max_height = 840;
    preview_nudge nudge;
};

export struct engine_defaults {
    video_defaults video;
    gimbal_settings gimbal;
    vidstab_settings vidstab;
    encode_defaults encode;
    audio_defaults audio;
    layout_defaults layout;
    preview_defaults preview;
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
    qsv_bitrate qsv;
    int intermediate_crf_delta = 4;
    int intermediate_crf_min = 14;
    std::string codec = "x264";
    std::string preset = "ultrafast";
    std::string audio_bitrate = "128k";
    std::string tag;
};

export result<engine_defaults> parse_engine_defaults(std::string_view content, engine_defaults d = {}) {
    struct int_binding    { std::string_view key; int& target; int low; int high; };
    struct double_binding { std::string_view key; double& target; double low; double high; };
    struct bool_binding   { std::string_view key; bool& target; };
    struct string_binding { std::string_view key; std::string& target; bool lower; bool non_empty; };

    std::array<int_binding, 39> ints{{
        {"video.fps",                      d.video.fps,                        1,    240},
        {"video.sharpen.luma_x",           d.video.sharpen.luma_x,             3,    23},
        {"video.sharpen.luma_y",           d.video.sharpen.luma_y,             3,    23},
        {"video.sharpen.chroma_x",         d.video.sharpen.chroma_x,           3,    23},
        {"video.sharpen.chroma_y",         d.video.sharpen.chroma_y,           3,    23},
        {"gimbal.radius",                  d.gimbal.radius,                    3,    300},
        {"vidstab.shakiness",              d.vidstab.shakiness,                1,    10},
        {"vidstab.accuracy",               d.vidstab.accuracy,                 1,    15},
        {"vidstab.step_size",              d.vidstab.step_size,                1,    32},
        {"encode.low.crf",                 d.encode.low.crf,                   0,    51},
        {"encode.medium.crf",              d.encode.medium.crf,                0,    51},
        {"encode.high.crf",                d.encode.high.crf,                  0,    51},
        {"encode.qsv.final_max_mbps",      d.encode.qsv.final_max_mbps,        2,    200},
        {"encode.qsv.intermediate_max_mbps", d.encode.qsv.intermediate_max_mbps, 2,  200},
        {"encode.intermediate_crf_delta",  d.encode.intermediate_crf_delta,    0,    20},
        {"encode.intermediate_crf_min",    d.encode.intermediate_crf_min,      0,    51},
        {"encode.threads.workers_x264",    d.encode.threads.workers_x264,      1,    64},
        {"encode.threads.workers_qsv",     d.encode.threads.workers_qsv,       1,    16},
        {"encode.threads.card",            d.encode.threads.card,              1,    64},
        {"encode.threads.clip",            d.encode.threads.clip,              1,    64},
        {"encode.threads.detect",          d.encode.threads.detect,            1,    64},
        {"encode.threads.final_pass",      d.encode.threads.final_pass,        1,    64},
        {"layout.journal.height",          d.layout.journal.height,            64,   1080},
        {"layout.journal.offset_x",        d.layout.journal.offset_x,          0,    1920},
        {"layout.blur.width",              d.layout.blur.width,                64,   1920},
        {"layout.blur.radius",             d.layout.blur.radius,               0,    64},
        {"layout.blur.power",              d.layout.blur.power,                1,    8},
        {"layout.style.subtitle_landscape", d.layout.style.subtitle_landscape, 8,    200},
        {"layout.style.subtitle_portrait", d.layout.style.subtitle_portrait,   8,    200},
        {"layout.style.note_size",         d.layout.style.note_size,           8,    200},
        {"layout.style.clock_landscape",   d.layout.style.clock_landscape,     8,    200},
        {"layout.style.clock_portrait",    d.layout.style.clock_portrait,      8,    200},
        {"layout.style.card_landscape",    d.layout.style.card_landscape,      8,    300},
        {"layout.style.card_portrait",     d.layout.style.card_portrait,       8,    300},
        {"preview.resolution",             d.preview.resolution,               120,  720},
        {"preview.max_memory_mb",          d.preview.max_memory_mb,            64,   16384},
        {"preview.width_landscape",        d.preview.width_landscape,          240,  3840},
        {"preview.width_portrait",         d.preview.width_portrait,           200,  2160},
        {"preview.max_height",             d.preview.max_height,               240,  2160},
    }};

    std::array<int_binding, 1> nudge_ints{{
        {"preview.nudge.radius",           d.preview.nudge.radius,             1,    300},
    }};

    std::array<double_binding, 40> doubles{{
        {"video.sharpen.luma_amount",         d.video.sharpen.luma_amount,         -2.0,   5.0},
        {"video.sharpen.chroma_amount",       d.video.sharpen.chroma_amount,       -2.0,   5.0},
        {"video.speed_blur_threshold",        d.video.speed_blur_threshold,        1.0,    100.0},
        {"gimbal.max_shift",                  d.gimbal.max_shift,                  0.0,    2000.0},
        {"gimbal.max_angle",                  d.gimbal.max_angle,                  0.0,    1.5},
        {"gimbal.strength",                   d.gimbal.strength,                   0.0,    2.0},
        {"gimbal.zoom",                       d.gimbal.zoom,                       0.0,    50.0},
        {"vidstab.margin",                    d.vidstab.margin,                    0.0,    10.0},
        {"vidstab.padding",                   d.vidstab.padding,                   0.0,    10.0},
        {"encode.qsv.final_mbps",             d.encode.qsv.final_mbps,             1.0,    200.0},
        {"encode.qsv.intermediate_mbps",      d.encode.qsv.intermediate_mbps,      1.0,    200.0},
        {"audio.polish.highpass",             d.audio.polish.highpass,             20.0,   500.0},
        {"audio.polish.denoise.reduction",    d.audio.polish.denoise.reduction,    0.0,    40.0},
        {"audio.polish.denoise.noise_floor",  d.audio.polish.denoise.noise_floor,  -80.0,  -10.0},
        {"audio.polish.compress.threshold",   d.audio.polish.compress.threshold,   -60.0,  0.0},
        {"audio.polish.compress.ratio",       d.audio.polish.compress.ratio,       1.0,    20.0},
        {"audio.polish.compress.attack",      d.audio.polish.compress.attack,      0.5,    500.0},
        {"audio.polish.compress.release",     d.audio.polish.compress.release,     10.0,   2000.0},
        {"audio.polish.compress.makeup",      d.audio.polish.compress.makeup,      0.0,    24.0},
        {"audio.loudnorm.integrated",         d.audio.loudnorm.integrated,         -70.0,  -5.0},
        {"audio.loudnorm.true_peak",          d.audio.loudnorm.true_peak,          -9.0,   0.0},
        {"audio.loudnorm.range",              d.audio.loudnorm.range,              1.0,    50.0},
        {"audio.duck.depth",                  d.audio.duck.depth,                  -60.0,  0.0},
        {"audio.duck.threshold",              d.audio.duck.threshold,              -90.0,  0.0},
        {"audio.duck.ceiling",                d.audio.duck.ceiling,                -20.0,  0.0},
        {"audio.duck.attack",                 d.audio.duck.attack,                 1.0,    2000.0},
        {"audio.duck.release",                d.audio.duck.release,                1.0,    5000.0},
        {"audio.duck.rms_window",             d.audio.duck.rms_window,             1.0,    500.0},
        {"audio.duck.lookahead",              d.audio.duck.lookahead,              0.0,    500.0},
        {"audio.fast_speed_threshold",        d.audio.fast_speed_threshold,        1.0,    100.0},
        {"audio.fast_gain",                   d.audio.fast_gain,                   -80.0,  20.0},
        {"layout.blur.brightness",            d.layout.blur.brightness,            -1.0,   1.0},
        {"layout.blur.saturation",            d.layout.blur.saturation,            0.0,    3.0},
        {"layout.blur.contrast",              d.layout.blur.contrast,              0.0,    3.0},
        {"layout.style.subtitle_y_landscape", d.layout.style.subtitle_y_landscape, 5.0,    99.0},
        {"layout.style.subtitle_y_portrait",  d.layout.style.subtitle_y_portrait,  5.0,    99.0},
        {"layout.style.clock_duration",       d.layout.style.clock_duration,       0.2,    60.0},
        {"preview.nudge.sigma_squared",       d.preview.nudge.sigma_squared,       1.0,    100000.0},
        {"preview.nudge.shift_step",          d.preview.nudge.shift_step,          0.5,    200.0},
        {"preview.nudge.angle_step",          d.preview.nudge.angle_step,          0.0005, 0.2},
    }};

    std::array<bool_binding, 7> bools{{
        {"video.sharpen.enabled",  d.video.sharpen.enabled},
        {"video.speed_blur",       d.video.speed_blur},
        {"encode.low.stabilize",   d.encode.low.stabilize},
        {"encode.medium.stabilize", d.encode.medium.stabilize},
        {"encode.high.stabilize",  d.encode.high.stabilize},
        {"encode.high.loudnorm",   d.encode.high.loudnorm},
        {"audio.polish.enabled",   d.audio.polish.enabled},
    }};

    std::array<string_binding, 17> strings{{
        {"video.scale_low",              d.video.scale_low,                 false, false},
        {"video.scale_high",             d.video.scale_high,                false, false},
        {"vidstab.interpolation",        d.vidstab.interpolation,           true,  false},
        {"vidstab.crop",                 d.vidstab.crop,                    true,  false},
        {"encode.default_resolution",    d.encode.default_resolution,       false, true},
        {"encode.low.preset",            d.encode.low.preset,               true,  false},
        {"encode.low.audio_bitrate",     d.encode.low.audio_bitrate,        false, false},
        {"encode.medium.preset",         d.encode.medium.preset,            true,  false},
        {"encode.medium.audio_bitrate",  d.encode.medium.audio_bitrate,     false, false},
        {"encode.high.preset",           d.encode.high.preset,              true,  false},
        {"encode.high.audio_bitrate",    d.encode.high.audio_bitrate,       false, false},
        {"layout.journal.background",    d.layout.journal.background,       false, false},
        {"layout.journal.border",        d.layout.journal.border,           false, false},
        {"layout.blur.border",           d.layout.blur.border,              false, false},
        {"layout.style.font",            d.layout.style.font,               false, true},
        {"layout.style.note_color",      d.layout.style.note_color,         false, false},
        {"layout.style.card_background", d.layout.style.card_background,    false, false},
    }};

    std::string error_msg;
    for_each_line(content, [&](int line_no, std::string_view raw_line) -> bool {
        std::string line = trim(raw_line);
        if (line.empty() || line[0] == '#') return true;

        auto eq = line.find('=');
        if (eq == std::string::npos || eq == 0) {
            error_msg = std::format("defaults.cfg:{}: expected 'key = value'", line_no);
            return false;
        }
        std::string key = to_lower(trim(std::string_view(line).substr(0, eq)));
        std::string value = trim(std::string_view(line).substr(eq + 1));
        std::string ctx = std::format("defaults.cfg:{} {}", line_no, key);

        if (key == "encode.low.codec" || key == "encode.medium.codec" || key == "encode.high.codec") {
            std::string codec = to_lower(value);
            if (codec != "x264" && codec != "qsv") {
                error_msg = std::format("defaults.cfg:{}: invalid codec '{}' (expected x264 or qsv)", line_no, value);
                return false;
            }
            if (key == "encode.low.codec") d.encode.low.codec = std::move(codec);
            else if (key == "encode.medium.codec") d.encode.medium.codec = std::move(codec);
            else d.encode.high.codec = std::move(codec);
            return true;
        }
        if (key == "preview.backend") {
            std::string backend = to_lower(value);
            if (backend != "auto" && backend != "d3d11" && backend != "gl") {
                error_msg = std::format("defaults.cfg:{}: invalid preview.backend '{}' (expected auto, d3d11, or gl)", line_no, value);
                return false;
            }
            d.preview.backend = std::move(backend);
            return true;
        }

        auto try_ints = [&](std::span<int_binding> table) -> int {
            for (auto& b : table) {
                if (key != b.key) continue;
                auto p = parse_number<int>(value, ctx);
                if (!p) { error_msg = std::move(p.error()); return -1; }
                b.target = std::clamp(*p, b.low, b.high);
                return 1;
            }
            return 0;
        };
        if (int r = try_ints(ints); r != 0) return r > 0;
        if (int r = try_ints(nudge_ints); r != 0) return r > 0;

        for (auto& b : doubles) {
            if (key != b.key) continue;
            auto p = parse_number<double>(value, ctx);
            if (!p) { error_msg = std::move(p.error()); return false; }
            b.target = std::clamp(*p, b.low, b.high);
            return true;
        }
        for (auto& b : bools) {
            if (key != b.key) continue;
            auto p = parse_bool(value, ctx);
            if (!p) { error_msg = std::move(p.error()); return false; }
            b.target = *p;
            return true;
        }
        for (auto& b : strings) {
            if (key != b.key) continue;
            if (!b.non_empty || !value.empty()) b.target = b.lower ? to_lower(value) : value;
            return true;
        }

        error_msg = std::format("defaults.cfg:{}: unknown key '{}'", line_no, key);
        return false;
    });

    if (!error_msg.empty()) return fail(std::move(error_msg));
    return d;
}

export result<gimbal_settings> parse_gimbal_settings(std::string_view content, gimbal_settings defaults = {}) {
    auto values = parse_key_values(content);
    auto read_int = [&](std::string_view key, int& dst) -> status {
        if (auto it = values.find(std::string(key)); it != values.end()) {
            auto p = parse_number<int>(it->second, std::format("gimbal {}", key));
            if (!p) return fail(std::move(p.error()));
            dst = *p;
        }
        return {};
    };
    auto read_double = [&](std::string_view key, double& dst) -> status {
        if (auto it = values.find(std::string(key)); it != values.end()) {
            auto p = parse_number<double>(it->second, std::format("gimbal {}", key));
            if (!p) return fail(std::move(p.error()));
            dst = *p;
        }
        return {};
    };
    if (auto st = read_int("radius", defaults.radius); !st) return fail(std::move(st.error()));
    if (auto st = read_double("shift", defaults.max_shift); !st) return fail(std::move(st.error()));
    if (auto st = read_double("angle", defaults.max_angle); !st) return fail(std::move(st.error()));
    if (auto st = read_double("strength", defaults.strength); !st) return fail(std::move(st.error()));
    if (auto st = read_double("zoom", defaults.zoom); !st) return fail(std::move(st.error()));
    return defaults;
}

export result<render_config> build_render_config(std::string_view resolution,
                                                 bool portrait,
                                                 std::optional<bool> stabilize_override,
                                                 std::string_view codec_override,
                                                 std::optional<int> crf_override,
                                                 int workers,
                                                 const engine_defaults& defaults = {}) {
    render_config config;
    config.fps = std::clamp(defaults.video.fps, 1, 240);
    config.workers = std::max(1, workers);
    config.qsv = defaults.encode.qsv;
    config.intermediate_crf_delta = defaults.encode.intermediate_crf_delta;
    config.intermediate_crf_min = defaults.encode.intermediate_crf_min;

    std::string text = to_lower(trim(resolution));
    int raw_width = 0;
    int raw_height = 0;

    if (auto cross = text.find('x'); cross != std::string::npos) {
        auto w = parse_number<int>(std::string_view(text).substr(0, cross), "--resolution width");
        auto h = parse_number<int>(std::string_view(text).substr(cross + 1), "--resolution height");
        if (!w) return fail(std::move(w.error()));
        if (!h) return fail(std::move(h.error()));
        raw_width = *w;
        raw_height = *h;
    } else {
        if (!text.empty() && text.back() == 'p') text.pop_back();
        auto side = parse_number<int>(text, "--resolution");
        if (!side) return fail(std::move(side.error()));
        int long_side = int(std::lround(*side * 16.0 / 9.0));
        raw_width = portrait ? *side : long_side;
        raw_height = portrait ? long_side : *side;
    }

    if (raw_width < 16 || raw_height < 16) {
        return fail("Invalid --resolution '{}': dimensions must be at least 16x16", resolution);
    }

    config.width = even_size(raw_width);
    config.height = even_size(raw_height);
    config.short_side = std::min(config.width, config.height);

    const encode_tier& tier = (config.short_side <= 240)
        ? defaults.encode.low
        : (config.short_side <= 540 ? defaults.encode.medium : defaults.encode.high);

    config.stabilize = tier.stabilize;
    config.codec = tier.codec;
    config.preset = tier.preset;
    config.crf = tier.crf;
    config.audio_bitrate = tier.audio_bitrate;
    config.loudnorm = tier.loudnorm;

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
