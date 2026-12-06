export module app.render;

import std;
import core.text;
import core.system;
import media.project;
import media.gimbal;
import media.audio;
import app.script;
import media.subtitle;

struct rendered_clip {
    std::filesystem::path video_path;
    double duration = 0.0;
    double effective_end = 0.0;
    std::optional<int> source_clock_seconds;
    bool has_audio = false;
};

std::string build_video_fade(double fade_in, double fade_out, double duration) {
    std::string chain;
    if (fade_in > 0.01) {
        double length = std::min(fade_in, duration);
        std::format_to(std::back_inserter(chain), ",fade=t=in:st=0:d={}", format_number(length, 3));
    }
    if (fade_out > 0.01) {
        double length = std::min(fade_out, duration);
        double start = std::max(0.0, duration - length);
        std::format_to(std::back_inserter(chain), ",fade=t=out:st={}:d={}", format_number(start, 3), format_number(length, 3));
    }
    return chain;
}

result<rendered_clip> render_video_clip(const workspace& ws,
                                        const clip& c,
                                        const std::string& default_vertical_layout,
                                        const render_config& config,
                                        const std::filesystem::path& cuts_directory) {
    const auto& d = ws.defaults;
    bool landscape = config.width > config.height;
    std::string quality_sig = (config.codec == "qsv" && !config.qsv_icq)
        ? std::format("vbr:{}:{}:{}", format_number(config.qsv_intermediate_mbps, 1), config.qsv_intermediate_max_mbps, config.fps)
        : std::format("crf:{}:{}:{}:{}", config.crf, config.intermediate_crf_delta, config.intermediate_crf_min, config.fps);
    std::string encode_sig = std::format(
        "{}|{}|{}|{}{}{}",
        config.codec, config.preset, quality_sig, config.tag,
        config.short_side > 540 ? "|q2" : "",
        config.qsv_icq ? "|icq" : "");

    if (c.kind == clip_kind::card) {
        double duration = std::max(0.5, c.duration);
        auto output = cuts_directory / std::format(
            "{}_{}.mp4", c.id,
            hash12(std::format("C|{}|{}|{}|{}|{}",
                               c.background_color, format_number(duration, 2),
                               format_number(c.fade_in, 2), format_number(c.fade_out, 2), encode_sig)));

        if (!valid_file(output)) {
            auto staging = temp_path(output, ".tmp.mp4");
            std::string fade_filter = build_video_fade(c.fade_in, c.fade_out, duration);
            auto cmd = ffmpeg_base(d.threads_card);
            cmd.insert(cmd.end(), {
                "-f", "lavfi",
                "-i", std::format("color=c={}:s={}x{}:r={}:d={}",
                                  c.background_color, config.width, config.height, config.fps, format_number(duration))
            });
            if (!fade_filter.empty()) cmd.insert(cmd.end(), {"-vf", fade_filter.substr(1)});
            cmd.push_back("-an");

            if (auto st = encode_video(std::move(cmd), config, false, staging, {}, c.id); !st) return fail(std::move(st.error()));
            if (auto st = filesystem::replace(staging, output); !st) return fail(std::move(st.error()));
        }

        auto actual = probe_duration(output);
        if (!actual) return fail(std::move(actual.error()));
        return rendered_clip{std::move(output), *actual, 0.0, std::nullopt, false};
    }

    auto source = ws.resolve_media(c.source);
    if (!source) return fail(std::move(source.error()));

    auto info = probe_media(*source);
    if (!info) return fail(std::move(info.error()));

    bool vertical = info->vertical;
    std::string layout = (landscape && vertical)
        ? (c.layout == "inherit" ? default_vertical_layout : c.layout)
        : "full";
    bool stabilize = (c.kind == clip_kind::video) && config.stabilize && c.stabilization != "raw";
    double speed = std::max(0.25, c.speed);

    double effective_end = c.end;
    if (c.kind == clip_kind::video && info->duration > 0.0) {
        if (c.start >= info->duration) {
            return fail("Clip '{}' start ({}s) exceeds media duration ({}s)",
                        c.id, format_number(c.start, 2), format_number(info->duration, 2));
        }
        effective_end = std::min(c.end, info->duration);
    }

    std::string gimbal_sig = "0";
    motion_window window{};
    gimbal_settings active_gimbal{};

    if (stabilize) {
        if (info->duration > 0.0) {
            window = compute_motion_window(ws, *source, c.start, effective_end, info->duration);
        } else {
            auto computed = compute_motion_window(ws, *source, c.start, effective_end);
            if (!computed) return fail(std::move(computed.error()));
            window = std::move(*computed);
        }

        if (c.custom_gimbal) {
            active_gimbal = c.gimbal;
            gimbal_sig = "custom|" + active_gimbal.cache_key();
        } else {
            auto cfg_path = ws.trf_gimbal_directory / ("w_" + window.key + ".cfg");
            auto nudge_path = ws.trf_gimbal_directory / ("w_" + window.key + ".nudge");
            auto loaded = load_gimbal_settings(cfg_path, default_gimbal_settings(d));
            if (!loaded) return fail(std::move(loaded.error()));
            active_gimbal = *loaded;
            gimbal_sig = std::format("live|{}|{}", active_gimbal.cache_key(), file_fingerprint(nudge_path));
        }
    }

    std::string scale_flags = "flags=" + (config.short_side > 540 ? d.scale_flags_high : d.scale_flags_low);
    std::string blur_filter = (c.kind == clip_kind::video && speed >= d.speed_blur_threshold &&
                               config.short_side > 240 && !d.speed_blur_filter.empty())
        ? (d.speed_blur_filter + ",")
        : "";
    std::string layout_sig = layout;
    if (layout == "journal") {
        layout_sig = std::format("journal|{}|{}|{}|{}", d.journal_bg, d.journal_border, d.journal_frame_h, d.journal_pos_x);
    } else if (layout == "blur") {
        layout_sig = std::format("blur|{}|{}|{}", d.blur_border, d.blur_frame_w, d.blur_bg_filter);
    }

    std::string source_stamp = file_fingerprint(*source);
    std::string clip_hash = hash12(std::format(
        "{}|{}|{}|{}|{}|{}|{}|{}|{}|{}|{}|{}|{}|{}|{}",
        int(c.kind), ws.media_key(*source), source_stamp,
        format_number(c.start, 2), format_number(effective_end, 2),
        format_number(c.duration, 2), format_number(speed, 3),
        format_number(c.fade_in, 2), format_number(c.fade_out, 2),
        c.filter, gimbal_sig, layout_sig, scale_flags, blur_filter, encode_sig));
    auto output = cuts_directory / std::format("{}_{}.mp4", c.id, clip_hash);

    if (valid_file(output)) {
        auto actual = probe_duration(output);
        if (!actual) return fail(std::move(actual.error()));
        return rendered_clip{std::move(output), *actual, effective_end, info->start_clock_seconds, info->has_audio};
    }

    std::filesystem::path input_path = *source;
    double read_start = c.start;
    double read_duration = std::max(0.05, effective_end - c.start);
    double output_duration = (c.kind == clip_kind::photo) ? std::max(0.5, c.duration) : (read_duration / speed);

    if (stabilize) {
        std::string sub_key = c.custom_gimbal
            ? std::format("{}_{}", window.key, hash12(active_gimbal.cache_key()))
            : window.key;
        auto trf_path = ws.trf_gimbal_directory / ("w_" + sub_key + ".trf");
        auto nudge_path = ws.trf_gimbal_directory / ("w_" + window.key + ".nudge");

        int window_side = config.short_side <= 540 ? even_size(config.short_side) : 0;
        auto window_dir = ws.work_directory / (window_side ? std::format("win_{}p", window_side) : "win_native");
        std::error_code error;
        std::filesystem::create_directories(window_dir, error);

        render_config win_config = config;
        if (window_side == 0) {
            if (info->width > 0 && info->height > 0) {
                win_config.width = even_size(info->width);
                win_config.height = even_size(info->height);
                win_config.short_side = std::min(win_config.width, win_config.height);
            }
        } else {
            double src_aspect = double(std::max(1, info->width)) / double(std::max(1, info->height));
            win_config.width = vertical ? window_side : even_size(int(std::lround(window_side * src_aspect)));
            win_config.height = vertical ? even_size(int(std::lround(window_side / src_aspect))) : window_side;
            win_config.short_side = std::min(win_config.width, win_config.height);
        }

        std::filesystem::path window_mp4;
        {
            auto mutex = lock_for_key("win|" + window.key);
            std::lock_guard lock(*mutex);

            auto raw_trf = ensure_raw_trf(ws, *source, window);
            if (!raw_trf) return fail(std::move(raw_trf.error()));

            bool trf_stale = !valid_file(trf_path, 500);
            if (!trf_stale) {
                std::error_code ts_error;
                auto trf_time = std::filesystem::last_write_time(trf_path, ts_error);
                if (!ts_error) {
                    auto is_newer = [&](const std::filesystem::path& dep) {
                        std::error_code dep_err;
                        return std::filesystem::is_regular_file(dep, dep_err) &&
                               std::filesystem::last_write_time(dep, dep_err) > trf_time;
                    };
                    if (is_newer(*raw_trf)) trf_stale = true;
                    if (!c.custom_gimbal) {
                        auto cfg_path = ws.trf_gimbal_directory / ("w_" + window.key + ".cfg");
                        if (is_newer(cfg_path) || is_newer(nudge_path)) trf_stale = true;
                    }
                }
            }

            if (trf_stale) {
                auto data = load_trf(*raw_trf, info->width, info->height);
                if (!data) return fail(std::move(data.error()));

                if (data->valid) {
                    std::vector<double> nx, ny, na;
                    bool has_nudge = !c.custom_gimbal && load_nudge(nudge_path, data->x.size(), nx, ny, na);
                    auto traj = solve_trajectory(*data, active_gimbal,
                                                 has_nudge ? &nx : nullptr,
                                                 has_nudge ? &ny : nullptr,
                                                 has_nudge ? &na : nullptr);
                    if (auto st = save_trf(*data, traj, trf_path); !st) return fail(std::move(st.error()));
                } else {
                    std::filesystem::copy_file(*raw_trf, trf_path, std::filesystem::copy_options::overwrite_existing, error);
                    if (error) return fail("Copy TRF failed: {}", error.message());
                }
            }

            std::string active_trf_stamp = file_fingerprint(trf_path);
            std::string win_unsharp = (config.short_side > 540 && !d.unsharp_filter.empty()) ? (d.unsharp_filter + ",") : "";
            std::string win_scale_flags = window_side ? d.scale_flags_low : "";
            window_mp4 = window_dir / std::format(
                "w_{}_{}.mp4", sub_key,
                hash12(std::format("v4|{}|{}|{}|{}|{}|{}|{}|{}|{}|{}|{}x{}{}",
                                   source_stamp, active_trf_stamp, active_gimbal.cache_key(),
                                   win_config.fps, d.vidstab_crop, d.vidstab_interpol, win_unsharp, win_scale_flags,
                                   win_config.codec,
                                   (win_config.codec == "qsv" && !win_config.qsv_icq)
                                       ? std::format("vbr:{}:{}", format_number(win_config.qsv_intermediate_mbps, 1), win_config.qsv_intermediate_max_mbps)
                                       : std::format("crf:{}:{}:{}", win_config.crf, win_config.intermediate_crf_delta, win_config.intermediate_crf_min),
                                   win_config.width, win_config.height,
                                   win_config.qsv_icq ? "|icq" : "")));

            if (!valid_file(window_mp4, 2000)) {
                std::string scale_filter = window_side
                    ? std::format("scale={}:flags={},",
                                  vertical ? std::format("{}:-2", window_side) : std::format("-2:{}", window_side),
                                  d.scale_flags_low)
                    : "";
                std::string video_filter = std::format(
                    "fps={},vidstabtransform=input={}:tripod=1:optzoom=0:zoom={}:crop={}:interpol={},{}trim=start={}:duration={},setpts=PTS-STARTPTS,{}setsar=1",
                    win_config.fps,
                    escape_filter(filesystem::utf8(trf_path.filename())),
                    format_number(active_gimbal.zoom, 1),
                    d.vidstab_crop, d.vidstab_interpol, win_unsharp,
                    format_number(window.pre_pad), format_number(window.keep_duration), scale_filter);

                auto staging = temp_path(window_mp4, ".tmp.mp4");
                auto cmd = ffmpeg_base(d.threads_clip);
                cmd.insert(cmd.end(), {
                    "-ss", format_number(window.decode_start),
                    "-t", format_number(window.decode_duration),
                    "-i", filesystem::utf8(*source),
                    "-vf", video_filter, "-an"
                });
                if (auto st = encode_video(std::move(cmd), win_config, false, staging, ws.trf_gimbal_directory, "win"); !st) {
                    return fail(std::move(st.error()));
                }
                if (auto st = filesystem::replace(staging, window_mp4); !st) return fail(std::move(st.error()));
            }
        }

        input_path = window_mp4;
        read_start = std::max(0.0, c.start - window.window_start);
    }

    std::string speed_filter = (c.kind == clip_kind::video && std::abs(speed - 1.0) > 1e-3)
        ? std::format("setpts=(PTS-STARTPTS)/{},", format_number(speed, 4))
        : "setpts=PTS-STARTPTS,";
    std::string custom_filter = c.filter.empty() ? "" : (c.filter + ",");
    std::string pre_filter = std::format("{}{}fps={},setpts=PTS-STARTPTS,{}", speed_filter, blur_filter, config.fps, custom_filter);
    std::string fade_filter = build_video_fade(c.fade_in, c.fade_out, output_duration);

    auto cmd = ffmpeg_base(d.threads_clip);
    if (c.kind == clip_kind::photo) {
        cmd.insert(cmd.end(), {"-loop", "1", "-t", format_number(output_duration), "-i", filesystem::utf8(input_path)});
    } else {
        cmd.insert(cmd.end(), {"-ss", format_number(read_start), "-t", format_number(read_duration), "-i", filesystem::utf8(input_path)});
    }

    if (layout == "journal") {
        double scale_factor = config.height / 1080.0;
        int border = std::max(1, int(std::lround(2.0 * scale_factor)));
        int frame_h = std::min(config.height - 2 * border, std::max(12, int(std::lround(double(d.journal_frame_h) * scale_factor / 2.0)) * 2));
        int frame_w = std::min(config.width - 2 * border, std::max(12, int(std::lround(frame_h * 9.0 / 16.0 / 2.0)) * 2));
        int pos_x = std::min(config.width - (frame_w + 2 * border), std::max(0, int(std::lround(double(d.journal_pos_x) * scale_factor))));
        int pos_y = std::max(0, (config.height - (frame_h + 2 * border)) / 2);

        std::string graph = std::format(
            "color=c={}:s={}x{}:r={}:d={}[bg];[0:v]{}scale={}:{}:force_original_aspect_ratio=increase:{},crop={}:{},pad={}:{}:{}:{}:color={}[fg];[bg][fg]overlay={}:{}:shortest=1,fps={},setsar=1{}[v]",
            d.journal_bg, config.width, config.height, config.fps, format_number(output_duration),
            pre_filter, frame_w, frame_h, scale_flags, frame_w, frame_h,
            frame_w + 2 * border, frame_h + 2 * border, border, border, d.journal_border,
            pos_x, pos_y, config.fps, fade_filter);
        cmd.insert(cmd.end(), {"-filter_complex", graph, "-map", "[v]"});
    } else if (layout == "blur") {
        double scale_factor = config.height / 1080.0;
        int border = std::max(1, int(std::lround(2.0 * scale_factor)));
        int frame_w = std::min(config.width - 2 * border, std::max(12, int(std::lround(double(d.blur_frame_w) * scale_factor / 2.0)) * 2));
        int pos_x = std::max(0, (config.width - (frame_w + 2 * border)) / 2);
        int blur_w = config.short_side <= 240 ? 64 : 120;
        int blur_h = config.short_side <= 240 ? 36 : 68;
        std::string bg_fx = d.blur_bg_filter.empty() ? "" : (d.blur_bg_filter + ",");

        std::string graph = std::format(
            "[0:v]{}split=2[b0][f0];"
            "[b0]scale={}:{}:force_original_aspect_ratio=increase,crop={}:{},{}"
            "scale={}:{}:flags=bilinear,setsar=1[bg];"
            "[f0]scale={}:{}:force_original_aspect_ratio=increase:{},crop={}:{},pad={}:{}:{}:0:color={}[fg];"
            "[bg][fg]overlay={}:0:shortest=1,fps={},setsar=1{}[v]",
            pre_filter, blur_w, blur_h, blur_w, blur_h, bg_fx, config.width, config.height,
            frame_w, config.height, scale_flags, frame_w, config.height,
            frame_w + 2 * border, config.height, border, d.blur_border, pos_x, config.fps, fade_filter);
        cmd.insert(cmd.end(), {"-filter_complex", graph, "-map", "[v]"});
    } else {
        std::string video_filter = std::format(
            "{}scale={}:{}:force_original_aspect_ratio=increase:{},crop={}:{},fps={},setsar=1{}",
            pre_filter, config.width, config.height, scale_flags, config.width, config.height, config.fps, fade_filter);
        cmd.insert(cmd.end(), {"-vf", video_filter});
    }

    cmd.insert(cmd.end(), {"-t", format_number(output_duration), "-an"});
    auto staging = temp_path(output, ".tmp.mp4");
    if (auto st = encode_video(std::move(cmd), config, false, staging, {}, c.id); !st) return fail(std::move(st.error()));
    if (auto st = filesystem::replace(staging, output); !st) return fail(std::move(st.error()));

    auto actual = probe_duration(output);
    if (!actual) return fail(std::move(actual.error()));
    return rendered_clip{std::move(output), *actual, effective_end, info->start_clock_seconds, info->has_audio};
}

result<std::filesystem::path> render_audio_clip(const workspace& ws,
                                                const clip& c,
                                                const rendered_clip& rendered,
                                                const std::filesystem::path& audio_directory) {
    if (c.kind != clip_kind::video || c.mute_audio || !rendered.has_audio) return std::filesystem::path{};

    auto source = ws.resolve_media(c.source);
    if (!source) return fail(std::move(source.error()));

    const auto& d = ws.defaults;
    double speed = std::max(0.25, c.speed);
    double end_time = rendered.effective_end > c.start ? rendered.effective_end : c.end;
    double read_duration = std::max(0.05, end_time - c.start);
    double target_duration = rendered.duration;
    double gain_db = c.gain_db.value_or(speed > d.audio_fast_speed_threshold ? d.audio_fast_gain_db : 0.0);
    double fade_in = std::min(target_duration, std::max(0.025, c.fade_in));
    double fade_out = std::min(target_duration, std::max(0.03, c.fade_out));
    bool apply_polish = (speed <= 1.2 && c.polish_audio && !d.audio_polish_filter.empty());

    std::string censor_key;
    for (const auto& span : c.censors) {
        std::format_to(std::back_inserter(censor_key), "{}-{};", format_number(span.start, 2), format_number(span.duration, 2));
    }

    auto output = audio_directory / std::format(
        "a_{}_{}.wav", c.id,
        hash12(std::format("{}|{}|{}|{}|{}|{}|{}|{}|{}|{}|{}",
                           ws.media_key(*source), file_fingerprint(*source),
                           format_number(c.start, 2), format_number(read_duration, 2),
                           format_number(speed, 3), apply_polish ? d.audio_polish_filter : "0",
                           format_number(gain_db, 1), format_number(target_duration, 2),
                           format_number(fade_in, 3), format_number(fade_out, 3), censor_key)));
    if (valid_file(output)) return output;

    std::vector<std::string> filters = {"asetpts=PTS-STARTPTS"};
    double remaining_speed = speed;
    if (std::abs(remaining_speed - 1.0) > 1e-3) {
        while (remaining_speed > 2.0) { filters.push_back("atempo=2.0"); remaining_speed /= 2.0; }
        while (remaining_speed < 0.5) { filters.push_back("atempo=0.5"); remaining_speed *= 2.0; }
        filters.push_back("atempo=" + format_number(remaining_speed, 4));
        filters.push_back("asetpts=PTS-STARTPTS");
    }
    if (apply_polish) filters.push_back(d.audio_polish_filter);
    if (std::abs(gain_db) > 0.05) filters.push_back("volume=" + format_signed(gain_db) + "dB");
    for (const auto& span : c.censors) {
        double s = std::max(0.0, span.start);
        double e = s + std::max(0.05, span.duration);
        filters.push_back(std::format("volume=enable='between(t,{},{})':volume=0", format_number(s), format_number(e)));
    }
    filters.insert(filters.end(), {
        "apad=whole_dur=" + format_number(target_duration),
        "atrim=0:" + format_number(target_duration),
        "afade=t=in:st=0:d=" + format_number(fade_in, 3),
        std::format("afade=t=out:st={}:d={}",
                    format_number(std::max(0.0, target_duration - fade_out), 3),
                    format_number(fade_out, 3))
    });

    std::string filter_chain;
    for (std::size_t i = 0; i < filters.size(); ++i) {
        if (i > 0) filter_chain.push_back(',');
        filter_chain += filters[i];
    }

    auto staging = temp_path(output, ".tmp.wav");
    auto cmd = ffmpeg_base();
    cmd.insert(cmd.end(), {
        "-ss", format_number(c.start),
        "-t", format_number(read_duration),
        "-i", filesystem::utf8(*source),
        "-vn", "-af", filter_chain,
        "-ar", "48000", "-ac", "2", "-c:a", "pcm_s16le",
        filesystem::utf8(staging)
    });
    if (auto st = run_checked(cmd, {}, "audio " + c.id); !st) return fail(std::move(st.error()));
    if (auto st = filesystem::replace(staging, output); !st) return fail(std::move(st.error()));
    return output;
}

result<std::filesystem::path> render_voiceover_clip(const workspace& ws,
                                                    const voiceover_entry& entry,
                                                    const std::filesystem::path& source,
                                                    const std::filesystem::path& audio_directory) {
    const auto& d = ws.defaults;
    if (!entry.polish || d.audio_polish_filter.empty()) return source;

    std::string key = hash12(std::format("{}|{}|{}|{}|{}",
                                         ws.media_key(source), file_fingerprint(source),
                                         d.audio_polish_filter,
                                         format_number(entry.source_start, 2),
                                         format_number(entry.duration, 2)));
    auto output = audio_directory / std::format("voiceover_{}.wav", key);

    auto mutex = lock_for_key("vo|" + key);
    std::lock_guard lock(*mutex);
    if (valid_file(output)) return output;

    auto cmd = ffmpeg_base();
    if (entry.source_start > 0.0) cmd.insert(cmd.end(), {"-ss", format_number(entry.source_start)});
    cmd.insert(cmd.end(), {"-i", filesystem::utf8(source)});
    if (entry.duration > 0.0) cmd.insert(cmd.end(), {"-t", format_number(entry.duration)});

    auto staging = temp_path(output, ".tmp.wav");
    cmd.insert(cmd.end(), {
        "-vn", "-af", "asetpts=PTS-STARTPTS," + d.audio_polish_filter,
        "-ar", "48000", "-ac", "2", "-c:a", "pcm_s16le",
        filesystem::utf8(staging)
    });
    if (auto st = run_checked(cmd, {}, "voiceover"); !st) return fail(std::move(st.error()));
    if (auto st = filesystem::replace(staging, output); !st) return fail(std::move(st.error()));
    return output;
}

std::string build_loudnorm_filter(const std::filesystem::path& mix_wav, const engine_defaults& d) {
    std::string base = std::format("loudnorm=I={}:TP={}:LRA={}",
                                   format_number(d.loudnorm_i, 1),
                                   format_number(d.loudnorm_tp, 1),
                                   format_number(d.loudnorm_lra, 1));
    std::string log_output;
    auto code = process::run({
        "ffmpeg", "-nostdin", "-hide_banner", "-loglevel", "info",
        "-i", filesystem::utf8(mix_wav),
        "-af", base + ":print_format=json",
        "-f", "null", "-"
    }, {}, true, &log_output, nullptr);
    if (!code || *code != 0) return base;

    auto open = log_output.rfind('{');
    auto close = log_output.rfind('}');
    if (open == std::string::npos || close == std::string::npos || close <= open) return base;
    std::string_view json(log_output.data() + open, close - open + 1);

    auto read_metric = [&](std::string_view key) -> std::optional<double> {
        std::string needle = std::format("\"{}\"", key);
        auto pos = json.find(needle);
        if (pos == std::string_view::npos) return std::nullopt;
        auto colon = json.find(':', pos + needle.size());
        if (colon == std::string_view::npos) return std::nullopt;
        auto q1 = json.find('"', colon + 1);
        if (q1 == std::string_view::npos) return std::nullopt;
        auto q2 = json.find('"', q1 + 1);
        if (q2 == std::string_view::npos) return std::nullopt;
        auto parsed = parse_number<double>(json.substr(q1 + 1, q2 - q1 - 1), key);
        return parsed ? std::optional<double>(*parsed) : std::nullopt;
    };

    auto in_i = read_metric("input_i");
    auto in_tp = read_metric("input_tp");
    auto in_lra = read_metric("input_lra");
    auto in_thresh = read_metric("input_thresh");
    auto offset = read_metric("target_offset");
    if (!in_i || !in_tp || !in_lra || !in_thresh || !offset || *in_i <= -70.0) return base;

    return std::format(
        "{}:measured_I={}:measured_TP={}:measured_LRA={}:measured_thresh={}:offset={}:linear=true",
        base, format_number(*in_i, 2), format_number(*in_tp, 2),
        format_number(*in_lra, 2), format_number(*in_thresh, 2), format_number(*offset, 2));
}

export status run_scan(const workspace& ws, const std::vector<std::string>& arguments) {
    bool force_init = false;
    for (std::size_t i = 2; i < arguments.size(); ++i) {
        if (arguments[i] == "--force-init") force_init = true;
        else return fail("Unknown argument for scan: {}", arguments[i]);
    }

    std::string index_text;
    std::string first_video;
    int video_count = 0;
    int image_count = 0;

    std::vector<std::pair<std::string, std::filesystem::path>> scan_roots;
    if (ws.config.media_directories.empty()) {
        scan_roots.emplace_back("", ws.root_directory);
    } else {
        for (const auto& folder : ws.config.media_directories) {
            auto full = folder.is_absolute() ? folder : (ws.root_directory / folder);
            scan_roots.emplace_back(to_slash(folder), full);
        }
    }

    std::error_code error;
    for (const auto& [prefix, directory] : scan_roots) {
        if (!std::filesystem::is_directory(directory, error)) continue;

        std::vector<std::filesystem::path> files;
        for (const auto& entry : std::filesystem::directory_iterator(directory, error)) {
            if (entry.is_regular_file(error)) files.push_back(entry.path());
        }
        std::ranges::sort(files);

        for (const auto& file : files) {
            std::string ext = to_lower(filesystem::utf8(file.extension()));
            bool is_video = (ext == ".mp4" || ext == ".mov");
            bool is_image = (ext == ".jpg" || ext == ".jpeg" || ext == ".png");
            if (!is_video && !is_image) continue;

            auto info = probe_media(file);
            if (!info) {
                emit(diag_level::warn, "Skipped '{}': {}", filesystem::utf8(file.filename()), info.error());
                continue;
            }

            std::string filename = filesystem::utf8(file.filename());
            if (is_video) {
                ++video_count;
                if (first_video.empty()) first_video = filename;
            } else {
                ++image_count;
            }

            std::string display_path = prefix.empty() ? filename : (prefix + "/" + filename);
            std::string row = std::format("{} | {} | {} | {}x{} | {}s",
                                          is_video ? "VID" : "IMG", display_path,
                                          info->vertical ? "9:16" : "16:9",
                                          info->width, info->height, format_number(info->duration, 2));
            index_text += row;
            index_text.push_back('\n');
            if (is_video) emit(diag_level::info, "  {}", row);
        }
    }

    if (auto st = write_text(ws.edit_directory / "media_index.txt", index_text); !st) return st;
    emit(diag_level::ok, "Indexed {} videos + {} images -> media_index.txt", video_count, image_count);

    auto script_path = ws.edit_directory / filesystem::path(ws.config.default_script);
    if (!std::filesystem::exists(script_path, error) || force_init) {
        std::string sample_video = first_video.empty() ? "clip_01.mp4" : first_video;
        std::string starter = std::format(
            "target 16:9 | journal\n"
            "# audio duck=-11.5 threshold=-34.0\n"
            "card intro | 2.5 | #181B19 | Project Title | Subtitle | fade_out=0.4\n"
            "clip c01 | {} | 0.0 | 8.0 | speed=1.0 stabilize=gimbal clock=1 fade_in=0.4\n"
            "# censor c01 | 2.5 | 0.6\n"
            "# subtitle c01 | 0.5 | 3.5 | group | Primary subtitle line. | Secondary line.\n"
            "# note c01 | 0.5 | 5.0 | 70 | 50 | On-screen note. | box=1 rotation=0\n"
            "# sfx c01 | 0.5 | pop.wav | gain=-3.0\n"
            "# voiceover c01 | 0.2 | narration.wav | gain=0.0 polish=1\n"
            "# music track.mp3 | intro | c01 | 0.0 | -7.0 | 0.6 | 1.2\n",
            sample_video);
        if (auto st = write_text(script_path, starter); !st) return st;
        emit(diag_level::ok, "Created -> {}", filesystem::utf8(script_path.filename()));
    }
    return {};
}

export status run_render(const workspace& ws, const std::vector<std::string>& arguments) {
    const auto& d = ws.defaults;
    std::string script_arg = ws.config.default_script;
    std::string resolution = d.default_resolution;
    std::string codec = "auto";
    std::optional<bool> stabilize_override;
    std::optional<int> crf_override;
    int workers = d.workers_x264;
    bool workers_explicit = false;

    for (std::size_t i = 2; i < arguments.size(); ++i) {
        const std::string& arg = arguments[i];
        if (arg == "--resolution" || arg == "-r") {
            if (i + 1 >= arguments.size()) return fail("Missing value for {}", arg);
            resolution = arguments[++i];
        } else if (arg == "--stabilize") {
            stabilize_override = true;
        } else if (arg == "--no-stabilize") {
            stabilize_override = false;
        } else if (arg == "--codec") {
            if (i + 1 >= arguments.size()) return fail("Missing value for --codec");
            codec = to_lower(arguments[++i]);
            if (codec != "auto" && codec != "x264" && codec != "qsv") {
                return fail("Invalid --codec '{}' (expected auto, x264, or qsv)", codec);
            }
        } else if (arg == "--crf") {
            if (i + 1 >= arguments.size()) return fail("Missing value for --crf");
            auto parsed = parse_number<int>(arguments[++i], "--crf");
            if (!parsed) return fail(std::move(parsed.error()));
            crf_override = *parsed;
        } else if (arg == "--workers" || arg == "-j") {
            if (i + 1 >= arguments.size()) return fail("Missing value for {}", arg);
            auto parsed = parse_number<int>(arguments[++i], "--workers");
            if (!parsed) return fail(std::move(parsed.error()));
            workers = *parsed;
            workers_explicit = true;
        } else if (!arg.empty() && arg[0] == '-') {
            return fail("Unknown option: {}", arg);
        } else if (!arg.empty()) {
            script_arg = arg;
        }
    }

    std::error_code error;
    auto script_path = filesystem::path(script_arg);
    if (!std::filesystem::is_regular_file(script_path, error)) {
        script_path = ws.edit_directory / script_path;
    }

    auto start_clock = std::chrono::steady_clock::now();
    std::string target_name = filesystem::utf8(script_path.stem());
    auto doc = load_script(script_path, ws.config.speakers, d);
    if (!doc) return fail(std::move(doc.error()));
    if (doc->clips.empty()) return fail("Script contains no clips");

    bool portrait = (doc->aspect == "9:16");
    auto config = build_render_config(resolution, portrait, stabilize_override, codec, crf_override, workers, d);
    if (!config) return fail(std::move(config.error()));

    if (config->codec == "qsv") {
        if (config->custom_crf) {
            if (has_qsv_icq_encoder()) {
                config->qsv_icq = true;
            } else if (!has_qsv_encoder()) {
                emit(diag_level::info, "h264_qsv unavailable -> using libx264");
                config->codec = "x264";
            } else {
                emit(diag_level::warn, "h264_qsv does not support --crf (ICQ) -> using bitrate mode (use --codec x264 for CRF)");
            }
        } else if (!has_qsv_encoder()) {
            emit(diag_level::info, "h264_qsv unavailable -> using libx264");
            config->codec = "x264";
        }
    }
    if (!workers_explicit && config->codec == "qsv") {
        config->workers = d.workers_qsv;
    }

    auto cuts_dir = ws.work_directory / ("cuts_" + config->tag);
    auto audio_dir = ws.work_directory / "audio_cuts";
    auto build_dir = ws.work_directory / std::format("build_{}_{}", target_name, config->tag);
    for (const auto& dir : {cuts_dir, audio_dir, build_dir}) {
        std::filesystem::create_directories(dir, error);
    }

    emit(diag_level::info, "[1/4] {} clips @ {}x{} (stabilize={}, {})",
         doc->clips.size(), config->width, config->height,
         config->stabilize ? "on" : "off", config->codec);

    std::vector<rendered_clip> rendered(doc->clips.size());
    if (auto st = parallel_for(doc->clips.size(), config->workers, [&](std::size_t idx) -> status {
            auto res = render_video_clip(ws, doc->clips[idx], doc->vertical_layout, *config, cuts_dir);
            if (!res) return fail(std::move(res.error()));
            rendered[idx] = std::move(*res);
            return {};
        }); !st) {
        return st;
    }

    std::vector<timeline_entry> timeline;
    timeline.reserve(doc->clips.size());
    std::unordered_map<std::string, std::size_t> index_by_id;
    double cursor = 0.0;
    for (std::size_t i = 0; i < doc->clips.size(); ++i) {
        index_by_id[doc->clips[i].id] = i;
        double dur = rendered[i].duration;
        timeline.push_back({&doc->clips[i], rendered[i].video_path, cursor, cursor + dur, dur, rendered[i].source_clock_seconds});
        cursor += dur;
    }

    emit(diag_level::info, "[2/4] Audio + Mix");
    std::vector<std::filesystem::path> audio_paths(doc->clips.size());
    if (auto st = parallel_for(doc->clips.size(), config->workers, [&](std::size_t idx) -> status {
            auto res = render_audio_clip(ws, doc->clips[idx], rendered[idx], audio_dir);
            if (!res) return fail(std::move(res.error()));
            audio_paths[idx] = std::move(*res);
            return {};
        }); !st) {
        return st;
    }

    std::vector<std::pair<std::size_t, std::filesystem::path>> vo_jobs;
    for (std::size_t i = 0; i < doc->voiceovers.size(); ++i) {
        const auto& entry = doc->voiceovers[i];
        if (!index_by_id.contains(entry.clip_id)) continue;
        auto resolved = ws.resolve_audio(entry.path);
        if (!resolved) {
            emit(diag_level::warn, "{}", resolved.error());
            continue;
        }
        vo_jobs.emplace_back(i, std::move(*resolved));
    }

    std::vector<std::filesystem::path> vo_paths(vo_jobs.size());
    if (auto st = parallel_for(vo_jobs.size(), config->workers, [&](std::size_t job) -> status {
            const auto& [idx, source_path] = vo_jobs[job];
            auto res = render_voiceover_clip(ws, doc->voiceovers[idx], source_path, audio_dir);
            if (!res) return fail(std::move(res.error()));
            vo_paths[job] = std::move(*res);
            return {};
        }); !st) {
        return st;
    }

    mix_spec spec;
    spec.duration = cursor;
    spec.duck_db = doc->audio.duck_db;
    spec.threshold_db = doc->audio.threshold_db;
    spec.attack_ms = d.audio_attack_ms;
    spec.release_ms = d.audio_release_ms;
    spec.ceiling_db = d.audio_ceiling_db;
    spec.rms_ms = d.audio_rms_ms;
    spec.lookahead_ms = d.audio_lookahead_ms;

    for (std::size_t i = 0; i < timeline.size(); ++i) {
        if (!audio_paths[i].empty()) {
            spec.clips.push_back({
                audio_bus::dialogue, filesystem::utf8(audio_paths[i]),
                timeline[i].start, 0.0, timeline[i].duration, 0.0, 0.0, 0.0
            });
        }
        if (timeline[i].item->mute_music) {
            spec.mutes.push_back({timeline[i].start, timeline[i].end, 120.0});
        }
    }

    for (std::size_t job = 0; job < vo_jobs.size(); ++job) {
        const auto& entry = doc->voiceovers[vo_jobs[job].first];
        std::size_t clip_idx = index_by_id[entry.clip_id];
        bool polished = entry.polish && !d.audio_polish_filter.empty();
        spec.clips.push_back({
            audio_bus::dialogue, filesystem::utf8(vo_paths[job]),
            timeline[clip_idx].start + std::max(0.0, entry.start),
            polished ? 0.0 : entry.source_start,
            polished ? 0.0 : entry.duration,
            entry.gain_db, entry.fade_in, entry.fade_out
        });
    }

    for (const auto& fx : doc->sfx) {
        auto found = index_by_id.find(fx.clip_id);
        if (found == index_by_id.end()) continue;
        auto resolved = ws.resolve_audio(fx.path);
        if (!resolved) {
            emit(diag_level::warn, "{}", resolved.error());
            continue;
        }
        spec.clips.push_back({
            audio_bus::effects, filesystem::utf8(*resolved),
            timeline[found->second].start + std::max(0.0, fx.start),
            fx.source_start, fx.duration, fx.gain_db, fx.fade_in, fx.fade_out
        });
    }

    for (const auto& track : doc->music) {
        auto music_path = ws.find_music(track.path);
        if (!music_path) {
            emit(diag_level::warn, "Music not found: {}", track.path);
            continue;
        }
        if (!index_by_id.contains(track.from_clip_id)) {
            emit(diag_level::warn, "Music start clip '{}' not found (using first clip)", track.from_clip_id);
        }
        if (!index_by_id.contains(track.to_clip_id)) {
            emit(diag_level::warn, "Music end clip '{}' not found (using last clip)", track.to_clip_id);
        }
        std::size_t from_idx = index_by_id.contains(track.from_clip_id) ? index_by_id[track.from_clip_id] : 0;
        std::size_t to_idx = std::max(
            from_idx, index_by_id.contains(track.to_clip_id) ? index_by_id[track.to_clip_id] : (timeline.size() - 1));
        spec.clips.push_back({
            audio_bus::music, filesystem::utf8(*music_path),
            timeline[from_idx].start, track.source_start,
            std::max(0.5, timeline[to_idx].end - timeline[from_idx].start),
            track.volume_db, track.fade_in, track.fade_out
        });
    }

    auto mix_wav = build_dir / "mix.wav";
    if (auto st = mix_audio(spec, mix_wav, config->workers); !st) return st;

    emit(diag_level::info, "[3/4] ASS/SRT + Concat");
    auto ass_path = build_dir / (target_name + ".ass");
    auto srt_path = config->short_side >= 720
        ? (ws.output_directory / (target_name + ".srt"))
        : std::filesystem::path{};

    int play_w = config->width >= config->height
        ? int(std::lround(1080.0 * config->width / std::max(1, config->height)))
        : 1080;
    int play_h = config->width >= config->height
        ? 1080
        : int(std::lround(1080.0 * config->height / std::max(1, config->width)));

    auto event_count = write_subtitles(timeline, *doc, ws.config, d, play_w, play_h, ass_path, srt_path);
    if (!event_count) return fail(std::move(event_count.error()));

    std::string concat_manifest;
    for (const auto& entry : timeline) {
        std::format_to(std::back_inserter(concat_manifest), "file '{}'\n", escape_concat(to_slash(entry.video_path)));
    }
    auto list_path = build_dir / "vlist.txt";
    auto concat_mp4 = build_dir / "concat_v.mp4";
    if (auto st = write_text(list_path, concat_manifest); !st) return st;

    auto concat_cmd = ffmpeg_base();
    concat_cmd.insert(concat_cmd.end(), {
        "-f", "concat", "-safe", "0", "-i", filesystem::utf8(list_path),
        "-c", "copy", filesystem::utf8(concat_mp4)
    });
    if (auto st = run_checked(concat_cmd, {}, "concat"); !st) return st;

    emit(diag_level::info, "[4/4] Final {}", *event_count == 0 ? "mux (copy)" : "encode");
    bool std_1080 = (config->width == 1920 && config->height == 1080) ||
                    (config->width == 1080 && config->height == 1920);
    bool std_aspect = std::abs(double(std::max(config->width, config->height)) / std::max(1, config->short_side) - 16.0 / 9.0) < 0.02;
    std::string suffix = std_1080
        ? ""
        : (std_aspect ? std::format("_{}p", config->short_side)
                      : std::format("_{}x{}", config->width, config->height));

    auto final_output = ws.output_directory / (target_name + suffix + ".mp4");
    auto final_staging = temp_path(build_dir / (target_name + suffix), ".tmp.mp4");

    auto final_cmd = ffmpeg_base(d.threads_final);
    final_cmd.insert(final_cmd.end(), {
        "-i", filesystem::utf8(concat_mp4), "-i", filesystem::utf8(mix_wav)
    });
    if (*event_count > 0) {
        final_cmd.insert(final_cmd.end(), {"-vf", "ass=" + escape_filter(filesystem::utf8(ass_path.filename()))});
    }
    final_cmd.insert(final_cmd.end(), {"-map", "0:v:0", "-map", "1:a:0"});
    if (config->loudnorm) {
        final_cmd.insert(final_cmd.end(), {"-af", build_loudnorm_filter(mix_wav, d)});
    }
    final_cmd.insert(final_cmd.end(), {
        "-c:a", "aac", "-b:a", config->audio_bitrate, "-ar", "48000", "-ac", "2", "-movflags", "+faststart"
    });

    if (*event_count == 0) {
        final_cmd.insert(final_cmd.end(), {"-c:v", "copy", filesystem::utf8(final_staging)});
        if (auto st = run_checked(final_cmd, {}, "final"); !st) return st;
    } else {
        if (auto st = encode_video(std::move(final_cmd), *config, true, final_staging, ass_path.parent_path(), "final"); !st) {
            return st;
        }
    }
    if (auto st = filesystem::replace(final_staging, final_output); !st) return st;

    double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - start_clock).count();
    double mb = double(std::filesystem::file_size(final_output, error)) / 1048576.0;
    emit(diag_level::ok, "{} ({}x{} | {}s | {} MB | {} ASS | {}s)",
         filesystem::utf8(final_output), config->width, config->height,
         format_number(cursor, 1), format_number(mb, 2), *event_count, format_number(elapsed, 1));
    return {};
}

export status run_mix_audio(const workspace& ws, const std::vector<std::string>& arguments) {
    if (arguments.size() < 4) {
        return fail("Usage: engine mix-audio <mix.txt> <output.wav>");
    }

    auto content = read_text(filesystem::path(arguments[2]));
    if (!content) return fail(std::move(content.error()));

    const auto& d = ws.defaults;
    mix_spec spec;
    spec.duck_db = d.audio_duck_db;
    spec.threshold_db = d.audio_threshold_db;
    spec.attack_ms = d.audio_attack_ms;
    spec.release_ms = d.audio_release_ms;
    spec.ceiling_db = d.audio_ceiling_db;
    spec.rms_ms = d.audio_rms_ms;
    spec.lookahead_ms = d.audio_lookahead_ms;

    std::istringstream stream(*content);
    int line_number = 0;

    for (std::string raw_line; std::getline(stream, raw_line);) {
        ++line_number;
        std::string line = trim(raw_line);
        if (line.empty() || line[0] == '#') continue;

        std::string location = std::format("mix:{}", line_number);
        auto sep = line.find_first_of(" \t");
        if (sep == std::string::npos) continue;

        std::string keyword = to_lower(line.substr(0, sep));
        std::string value = trim(std::string_view(line).substr(sep + 1));
        auto fields = split(value, '|');

        auto parse_opt = [&](std::size_t index, double fallback, std::string_view label) -> result<double> {
            if (index >= fields.size() || fields[index].empty()) return fallback;
            return parse_number<double>(fields[index], std::format("{} {}", location, label));
        };

        if (keyword == "duration") {
            auto parsed = parse_number<double>(value, location + " duration");
            if (!parsed) return fail(std::move(parsed.error()));
            spec.duration = *parsed;
        } else if (keyword == "duck_db") {
            auto parsed = parse_number<double>(value, location + " duck_db");
            if (!parsed) return fail(std::move(parsed.error()));
            spec.duck_db = *parsed;
        } else if (keyword == "threshold_db") {
            auto parsed = parse_number<double>(value, location + " threshold_db");
            if (!parsed) return fail(std::move(parsed.error()));
            spec.threshold_db = *parsed;
        } else if (keyword == "mute" && fields.size() >= 2) {
            auto s = parse_number<double>(fields[0], location + " mute start");
            auto e = parse_number<double>(fields[1], location + " mute end");
            auto ramp = parse_opt(2, 40.0, "mute ramp");
            if (!s) return fail(std::move(s.error()));
            if (!e) return fail(std::move(e.error()));
            if (!ramp) return fail(std::move(ramp.error()));
            spec.mutes.push_back({*s, *e, *ramp});
        } else if ((keyword == "dialogue" || keyword == "music" || keyword == "sfx") && !fields.empty()) {
            audio_bus bus = (keyword == "dialogue")
                ? audio_bus::dialogue
                : (keyword == "music" ? audio_bus::music : audio_bus::effects);
            auto t_start = parse_opt(1, 0.0, "timeline start");
            auto s_start = parse_opt(2, 0.0, "source start");
            auto dur = parse_opt(3, 0.0, "duration");
            auto gain = parse_opt(4, 0.0, "gain");
            auto fi = parse_opt(5, 0.0, "fade_in");
            auto fo = parse_opt(6, 0.0, "fade_out");
            if (!t_start) return fail(std::move(t_start.error()));
            if (!s_start) return fail(std::move(s_start.error()));
            if (!dur) return fail(std::move(dur.error()));
            if (!gain) return fail(std::move(gain.error()));
            if (!fi) return fail(std::move(fi.error()));
            if (!fo) return fail(std::move(fo.error()));

            spec.clips.push_back({bus, fields[0], *t_start, *s_start, *dur, *gain, *fi, *fo});
        }
    }

    return mix_audio(spec, filesystem::path(arguments[3]), d.workers_x264);
}
