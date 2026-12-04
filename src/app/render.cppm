export module app.render;

import std;
import core.text;
import core.system;
import media.project;
import media.gimbal;
import media.audio;
import app.script;
import media.subtitle;

struct RenderedClip {
    std::filesystem::path video_path;
    double duration = 0.0;
    std::optional<int> source_clock_seconds;
    bool has_audio = false;
};

std::string build_video_fade(double fade_in, double fade_out, double duration) {
    std::string chain;
    if (fade_in > 0.01) {
        double length = std::min(fade_in, duration);
        chain += std::format(",fade=t=in:st=0:d={}", format_number(length, 3));
    }
    if (fade_out > 0.01) {
        double length = std::min(fade_out, duration);
        double start = std::max(0.0, duration - length);
        chain += std::format(",fade=t=out:st={}:d={}", format_number(start, 3), format_number(length, 3));
    }
    return chain;
}

Result<RenderedClip> render_video_clip(const Workspace& workspace,
                                       const Clip& clip,
                                       const std::string& default_vertical_layout,
                                       const RenderConfig& config,
                                       const std::filesystem::path& cuts_directory) {
    const auto& d = workspace.defaults;
    bool landscape = config.width > config.height;
    std::string quality_sig = (config.codec == "qsv" && !config.qsv_icq)
        ? std::format("vbr:{}:{}:{}", format_number(config.qsv_intermediate_mbps, 1), config.qsv_intermediate_max_mbps, config.fps)
        : std::format("crf:{}:{}:{}:{}", config.crf, config.intermediate_crf_delta, config.intermediate_crf_min, config.fps);
    std::string encode_signature = std::format(
        "{}|{}|{}|{}{}{}",
        config.codec,
        config.preset,
        quality_sig,
        config.tag,
        config.short_side > 540 ? "|q2" : "",
        config.qsv_icq ? "|icq" : "");

    if (clip.kind == ClipKind::Card) {
        double duration = std::max(0.5, clip.duration);
        auto output = cuts_directory / std::format(
            "{}_{}.mp4",
            clip.id,
            hash12(std::format("C|{}|{}|{}|{}|{}",
                               clip.background_color,
                               format_number(duration, 2),
                               format_number(clip.fade_in, 2),
                               format_number(clip.fade_out, 2),
                               encode_signature)));

        if (!is_valid_file(output)) {
            auto temp = output;
            temp += ".tmp.mp4";
            std::string fade_filter = build_video_fade(clip.fade_in, clip.fade_out, duration);
            std::vector<std::string> command = {
                "ffmpeg", "-nostdin", "-y", "-hide_banner", "-loglevel", "warning",
                "-threads", std::to_string(d.threads_card),
                "-f", "lavfi",
                "-i", std::format("color=c={}:s={}x{}:r={}:d={}",
                                  clip.background_color, config.width, config.height, config.fps, format_number(duration))
            };
            if (!fade_filter.empty()) {
                command.insert(command.end(), {"-vf", fade_filter.substr(1)});
            }
            command.push_back("-an");

            auto status = encode_video(std::move(command), config, false, temp, {}, clip.id);
            if (!status) return fail(std::move(status.error()));
            if (auto moved = replace_file(temp, output); !moved) return fail(std::move(moved.error()));
        }

        auto actual_duration = probe_duration(output);
        if (!actual_duration) return fail(std::move(actual_duration.error()));
        return RenderedClip{std::move(output), *actual_duration, std::nullopt, false};
    }

    auto source = workspace.resolve_media(clip.source);
    if (!source) return fail(std::move(source.error()));

    auto info = probe_media(*source);
    if (!info) return fail(std::move(info.error()));

    bool vertical = info->vertical;

    std::string layout = (landscape && vertical)
        ? (clip.layout == "inherit" ? default_vertical_layout : clip.layout)
        : "full";
    bool stabilize = (clip.kind == ClipKind::Video) && config.stabilize && clip.stabilization != "raw";
    double speed = std::max(0.25, clip.speed);

    double effective_end = clip.end;
    if (clip.kind == ClipKind::Video && info->duration > 0.0) {
        if (clip.start >= info->duration) {
            return fail(std::format("Clip '{}' start ({}s) exceeds media duration ({}s)",
                                    clip.id, format_number(clip.start, 2), format_number(info->duration, 2)));
        }
        effective_end = std::min(clip.end, info->duration);
    }

    std::string gimbal_signature = "0";
    MotionWindow window{};
    GimbalSettings active_gimbal{};

    if (stabilize) {
        auto computed = compute_motion_window(workspace, *source, clip.start, effective_end);
        if (!computed) return fail(std::move(computed.error()));
        window = std::move(*computed);

        if (clip.custom_gimbal) {
            active_gimbal = clip.gimbal;
            gimbal_signature = "custom|" + active_gimbal.cache_key();
        } else {
            auto config_path = workspace.trf_gimbal_directory / ("w_" + window.key + ".cfg");
            auto nudge_path = workspace.trf_gimbal_directory / ("w_" + window.key + ".nudge");

            auto loaded = load_gimbal_settings(config_path, default_gimbal_settings(d));
            if (!loaded) return fail(std::move(loaded.error()));
            active_gimbal = *loaded;

            std::string nudge_stamp = file_fingerprint(nudge_path);
            gimbal_signature = std::format("live|{}|{}", active_gimbal.cache_key(), nudge_stamp);
        }
    }

    std::string scale_flags = "flags=" + (config.short_side > 540 ? d.scale_flags_high : d.scale_flags_low);
    std::string blur_filter = (clip.kind == ClipKind::Video && speed >= d.speed_blur_threshold &&
                               config.short_side > 240 && !d.speed_blur_filter.empty())
        ? (d.speed_blur_filter + ",")
        : "";
    std::string layout_signature = layout;
    if (layout == "journal") {
        layout_signature = std::format("journal|{}|{}|{}|{}", d.journal_bg, d.journal_border, d.journal_frame_h, d.journal_pos_x);
    } else if (layout == "blur") {
        layout_signature = std::format("blur|{}|{}|{}", d.blur_border, d.blur_frame_w, d.blur_bg_filter);
    }

    std::string source_stamp = file_fingerprint(*source);
    std::string clip_hash = hash12(std::format(
        "{}|{}|{}|{}|{}|{}|{}|{}|{}|{}|{}|{}|{}|{}|{}",
        int(clip.kind), workspace.media_key(*source), source_stamp,
        format_number(clip.start, 2), format_number(effective_end, 2),
        format_number(clip.duration, 2), format_number(speed, 3),
        format_number(clip.fade_in, 2), format_number(clip.fade_out, 2),
        clip.filter, gimbal_signature, layout_signature, scale_flags, blur_filter, encode_signature));
    auto output = cuts_directory / std::format("{}_{}.mp4", clip.id, clip_hash);
    if (is_valid_file(output)) {
        auto actual_duration = probe_duration(output);
        if (!actual_duration) return fail(std::move(actual_duration.error()));
        return RenderedClip{std::move(output), *actual_duration, info->start_clock_seconds, info->has_audio};
    }

    std::filesystem::path input_path = *source;
    double read_start = clip.start;
    double read_duration = std::max(0.05, effective_end - clip.start);
    double output_duration = (clip.kind == ClipKind::Photo) ? std::max(0.5, clip.duration) : (read_duration / speed);

    if (stabilize) {
        std::string sub_key = clip.custom_gimbal
            ? std::format("{}_{}", window.key, hash12(active_gimbal.cache_key()))
            : window.key;
        auto trf_path = workspace.trf_gimbal_directory / ("w_" + sub_key + ".trf");
        auto nudge_path = workspace.trf_gimbal_directory / ("w_" + window.key + ".nudge");

        int window_side = config.short_side <= 540 ? even_size(config.short_side) : 0;
        auto window_directory = workspace.work_directory / (window_side ? std::format("win_{}p", window_side) : "win_native");
        std::error_code error;
        std::filesystem::create_directories(window_directory, error);

        RenderConfig win_config = config;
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

            auto raw_trf = ensure_raw_trf(workspace, *source, window);
            if (!raw_trf) return fail(std::move(raw_trf.error()));

            bool trf_stale = !is_valid_file(trf_path, 500);
            if (!trf_stale) {
                std::error_code ts_error;
                auto trf_time = std::filesystem::last_write_time(trf_path, ts_error);
                if (!ts_error) {
                    auto is_newer = [&](const std::filesystem::path& dep) {
                        std::error_code dep_error;
                        return std::filesystem::is_regular_file(dep, dep_error) &&
                               std::filesystem::last_write_time(dep, dep_error) > trf_time;
                    };
                    if (is_newer(*raw_trf)) trf_stale = true;
                    if (!clip.custom_gimbal) {
                        auto cfg_path = workspace.trf_gimbal_directory / ("w_" + window.key + ".cfg");
                        if (is_newer(cfg_path) || is_newer(nudge_path)) trf_stale = true;
                    }
                }
            }

            if (trf_stale) {
                auto trf_data = load_trf(*raw_trf, info->width, info->height);
                if (!trf_data) return fail(std::move(trf_data.error()));

                if (trf_data->valid) {
                    std::vector<double> nudge_x, nudge_y, nudge_angle;
                    bool has_nudge = !clip.custom_gimbal &&
                        load_nudge(nudge_path, trf_data->x.size(), nudge_x, nudge_y, nudge_angle);
                    auto trajectory = solve_trajectory(
                        *trf_data, active_gimbal,
                        has_nudge ? &nudge_x : nullptr,
                        has_nudge ? &nudge_y : nullptr,
                        has_nudge ? &nudge_angle : nullptr);
                    if (auto saved = save_trf(*trf_data, trajectory, trf_path); !saved) {
                        return fail(std::move(saved.error()));
                    }
                } else {
                    std::filesystem::copy_file(*raw_trf, trf_path, std::filesystem::copy_options::overwrite_existing, error);
                    if (error) return fail("Copy TRF failed: " + error.message());
                }
            }

            std::string active_trf_stamp = file_fingerprint(trf_path);
            std::string win_unsharp = (config.short_side > 540 && !d.unsharp_filter.empty())
                ? (d.unsharp_filter + ",")
                : "";
            std::string win_scale_flags = window_side ? d.scale_flags_low : "";
            window_mp4 = window_directory / std::format(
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

            if (!is_valid_file(window_mp4, 2000)) {

                std::string scale_filter = window_side
                    ? std::format("scale={}:flags={},",
                                  vertical ? std::format("{}:-2", window_side) : std::format("-2:{}", window_side),
                                  d.scale_flags_low)
                    : "";
                std::string video_filter = std::format(
                    "fps={},vidstabtransform=input={}:tripod=1:optzoom=0:zoom={}:crop={}:interpol={},{}trim=start={}:duration={},setpts=PTS-STARTPTS,{}setsar=1",
                    win_config.fps,
                    escape_filter(to_utf8(trf_path.filename())),
                    format_number(active_gimbal.zoom, 1),
                    d.vidstab_crop, d.vidstab_interpol,
                    win_unsharp,
                    format_number(window.pre_pad),
                    format_number(window.keep_duration),
                    scale_filter);

                auto temp = window_mp4;
                temp += ".tmp.mp4";
                auto status = encode_video({
                    "ffmpeg", "-nostdin", "-y", "-hide_banner", "-loglevel", "warning",
                    "-threads", std::to_string(d.threads_clip),
                    "-ss", format_number(window.decode_start),
                    "-t", format_number(window.decode_duration),
                    "-i", to_utf8(*source),
                    "-vf", video_filter, "-an"
                }, win_config, false, temp, workspace.trf_gimbal_directory, "win");
                if (!status) return fail(std::move(status.error()));
                if (auto moved = replace_file(temp, window_mp4); !moved) return fail(std::move(moved.error()));
            }
        }

        input_path = window_mp4;
        read_start = std::max(0.0, clip.start - window.window_start);
    }

    std::string speed_filter = (clip.kind == ClipKind::Video && std::abs(speed - 1.0) > 1e-3)
        ? std::format("setpts=(PTS-STARTPTS)/{},", format_number(speed, 4))
        : "setpts=PTS-STARTPTS,";
    std::string custom_filter = clip.filter.empty() ? "" : (clip.filter + ",");
    std::string pre_filter = std::format("{}{}fps={},setpts=PTS-STARTPTS,{}",
                                         speed_filter, blur_filter, config.fps, custom_filter);
    std::string fade_filter = build_video_fade(clip.fade_in, clip.fade_out, output_duration);

    std::vector<std::string> command = {
        "ffmpeg", "-nostdin", "-y", "-hide_banner", "-loglevel", "warning",
        "-threads", std::to_string(d.threads_clip)
    };
    if (clip.kind == ClipKind::Photo) {
        command.insert(command.end(), {"-loop", "1", "-t", format_number(output_duration), "-i", to_utf8(input_path)});
    } else {
        command.insert(command.end(), {"-ss", format_number(read_start), "-t", format_number(read_duration), "-i", to_utf8(input_path)});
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
        command.insert(command.end(), {"-filter_complex", graph, "-map", "[v]"});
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
        command.insert(command.end(), {"-filter_complex", graph, "-map", "[v]"});
    } else {
        std::string video_filter = std::format(
            "{}scale={}:{}:force_original_aspect_ratio=increase:{},crop={}:{},fps={},setsar=1{}",
            pre_filter, config.width, config.height, scale_flags, config.width, config.height, config.fps, fade_filter);
        command.insert(command.end(), {"-vf", video_filter});
    }

    command.insert(command.end(), {"-t", format_number(output_duration), "-an"});
    auto temp = output;
    temp += ".tmp.mp4";
    if (auto status = encode_video(command, config, false, temp, {}, clip.id); !status) {
        return fail(std::move(status.error()));
    }
    if (auto moved = replace_file(temp, output); !moved) return fail(std::move(moved.error()));

    auto actual_duration = probe_duration(output);
    if (!actual_duration) return fail(std::move(actual_duration.error()));
    return RenderedClip{std::move(output), *actual_duration, info->start_clock_seconds, info->has_audio};
}

Result<std::filesystem::path> render_audio_clip(const Workspace& workspace,
                                                const Clip& clip,
                                                bool has_audio,
                                                double target_duration,
                                                const std::filesystem::path& audio_directory) {
    if (clip.kind != ClipKind::Video || clip.mute_audio || !has_audio) return std::filesystem::path{};

    auto source = workspace.resolve_media(clip.source);
    if (!source) return fail(std::move(source.error()));

    const auto& d = workspace.defaults;
    double speed = std::max(0.25, clip.speed);
    double read_duration = std::max(0.05, clip.end - clip.start);
    double gain_db = clip.gain_db.value_or(speed > d.audio_fast_speed_threshold ? d.audio_fast_gain_db : 0.0);
    double fade_in = std::min(target_duration, std::max(0.025, clip.fade_in));
    double fade_out = std::min(target_duration, std::max(0.03, clip.fade_out));
    bool apply_polish = (speed <= 1.2 && clip.polish_audio && !d.audio_polish_filter.empty());

    std::string censor_key;
    for (const auto& censor : clip.censors) {
        censor_key += std::format("{}-{};", format_number(censor.start, 2), format_number(censor.duration, 2));
    }

    auto output = audio_directory / std::format(
        "a_{}_{}.wav", clip.id,
        hash12(std::format("{}|{}|{}|{}|{}|{}|{}|{}|{}|{}|{}",
                           workspace.media_key(*source),
                           file_fingerprint(*source),
                           format_number(clip.start, 2),
                           format_number(read_duration, 2),
                           format_number(speed, 3),
                           apply_polish ? d.audio_polish_filter : "0",
                           format_number(gain_db, 1),
                           format_number(target_duration, 2),
                           format_number(fade_in, 3),
                           format_number(fade_out, 3),
                           censor_key)));
    if (is_valid_file(output)) return output;

    std::vector<std::string> filters = {"asetpts=PTS-STARTPTS"};
    double remaining_speed = speed;
    if (std::abs(remaining_speed - 1.0) > 1e-3) {
        while (remaining_speed > 2.0) {
            filters.push_back("atempo=2.0");
            remaining_speed /= 2.0;
        }
        while (remaining_speed < 0.5) {
            filters.push_back("atempo=0.5");
            remaining_speed *= 2.0;
        }
        filters.push_back("atempo=" + format_number(remaining_speed, 4));
        filters.push_back("asetpts=PTS-STARTPTS");
    }

    if (apply_polish) {
        filters.push_back(d.audio_polish_filter);
    }
    if (std::abs(gain_db) > 0.05) {
        filters.push_back("volume=" + format_signed(gain_db) + "dB");
    }
    for (const auto& censor : clip.censors) {
        double start = std::max(0.0, censor.start);
        double end = start + std::max(0.05, censor.duration);
        filters.push_back(std::format("volume=enable='between(t,{},{})':volume=0",
                                      format_number(start), format_number(end)));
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

    auto temp = output;
    temp += ".tmp.wav";
    auto status = run_checked({
        "ffmpeg", "-nostdin", "-y", "-hide_banner", "-loglevel", "warning",
        "-ss", format_number(clip.start),
        "-t", format_number(read_duration),
        "-i", to_utf8(*source),
        "-vn", "-af", filter_chain,
        "-ar", "48000", "-ac", "2", "-c:a", "pcm_s16le",
        to_utf8(temp)
    }, {}, "audio " + clip.id);
    if (!status) return fail(std::move(status.error()));

    if (auto moved = replace_file(temp, output); !moved) return fail(std::move(moved.error()));
    return output;
}

Result<std::filesystem::path> render_voiceover_clip(const Workspace& workspace,
                                                    const VoiceoverEntry& entry,
                                                    const std::filesystem::path& source,
                                                    const std::filesystem::path& audio_directory) {
    const auto& d = workspace.defaults;
    if (!entry.polish || d.audio_polish_filter.empty()) return source;

    std::string stamp = file_fingerprint(source);

    auto output = audio_directory / std::format(
        "voiceover_{}.wav",
        hash12(std::format("{}|{}|{}|{}|{}",
                           workspace.media_key(source),
                           stamp,
                           d.audio_polish_filter,
                           format_number(entry.source_start, 2),
                           format_number(entry.duration, 2))));
    if (is_valid_file(output)) return output;

    std::vector<std::string> command = {"ffmpeg", "-nostdin", "-y", "-hide_banner", "-loglevel", "warning"};
    if (entry.source_start > 0.0) {
        command.insert(command.end(), {"-ss", format_number(entry.source_start)});
    }
    command.insert(command.end(), {"-i", to_utf8(source)});
    if (entry.duration > 0.0) {
        command.insert(command.end(), {"-t", format_number(entry.duration)});
    }

    auto temp = output;
    temp += ".tmp.wav";
    command.insert(command.end(), {
        "-vn", "-af", "asetpts=PTS-STARTPTS," + d.audio_polish_filter,
        "-ar", "48000", "-ac", "2", "-c:a", "pcm_s16le",
        to_utf8(temp)
    });
    if (auto status = run_checked(command, {}, "voiceover"); !status) {
        return fail(std::move(status.error()));
    }
    if (auto moved = replace_file(temp, output); !moved) return fail(std::move(moved.error()));
    return output;
}

std::string build_loudnorm_filter(const std::filesystem::path& mix_wav, const EngineDefaults& d) {
    std::string base = std::format("loudnorm=I={}:TP={}:LRA={}",
                                   format_number(d.loudnorm_i, 1),
                                   format_number(d.loudnorm_tp, 1),
                                   format_number(d.loudnorm_lra, 1));
    std::string log_output;
    auto code = run_process({
        "ffmpeg", "-nostdin", "-hide_banner", "-loglevel", "info",
        "-i", to_utf8(mix_wav),
        "-af", base + ":print_format=json",
        "-f", "null", "-"
    }, {}, true, &log_output, nullptr);

    if (!code || *code != 0) return base;

    auto brace_open = log_output.rfind('{');
    auto brace_close = log_output.rfind('}');
    if (brace_open == std::string::npos || brace_close == std::string::npos || brace_close <= brace_open) {
        return base;
    }
    std::string_view json(log_output.data() + brace_open, brace_close - brace_open + 1);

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
        if (!parsed) return std::nullopt;
        return *parsed;
    };

    auto in_i = read_metric("input_i");
    auto in_tp = read_metric("input_tp");
    auto in_lra = read_metric("input_lra");
    auto in_thresh = read_metric("input_thresh");
    auto offset = read_metric("target_offset");
    if (!in_i || !in_tp || !in_lra || !in_thresh || !offset || *in_i <= -70.0) {
        return base;
    }

    return std::format(
        "{}:measured_I={}:measured_TP={}:measured_LRA={}:measured_thresh={}:offset={}:linear=true",
        base,
        format_number(*in_i, 2),
        format_number(*in_tp, 2),
        format_number(*in_lra, 2),
        format_number(*in_thresh, 2),
        format_number(*offset, 2));
}

export Status run_scan(const Workspace& workspace, const std::vector<std::string>& arguments) {
    bool force_init = arguments.size() > 2 && arguments[2] == "--force-init";
    std::ostringstream index_stream;
    std::string first_video;
    int video_count = 0;
    int image_count = 0;

    std::vector<std::pair<std::string, std::filesystem::path>> scan_roots;
    if (workspace.config.media_directories.empty()) {
        scan_roots.emplace_back("", workspace.root_directory);
    } else {
        for (const auto& folder : workspace.config.media_directories) {
            auto full_path = folder.is_absolute() ? folder : (workspace.root_directory / folder);
            scan_roots.emplace_back(to_posix(folder), full_path);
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
            std::string extension = to_lower(to_utf8(file.extension()));
            bool is_video = (extension == ".mp4" || extension == ".mov");
            bool is_image = (extension == ".jpg" || extension == ".jpeg" || extension == ".png");
            if (!is_video && !is_image) continue;

            auto info = probe_media(file);
            if (!info) {
                std::cerr << std::format("[Warning] Skipped '{}': {}\n", to_utf8(file.filename()), info.error());
                continue;
            }

            std::string filename = to_utf8(file.filename());
            if (is_video) {
                ++video_count;
                if (first_video.empty()) first_video = filename;
            } else {
                ++image_count;
            }

            std::string display_path = prefix.empty() ? filename : (prefix + "/" + filename);
            std::string row = std::format("{} | {} | {} | {}x{} | {}s\n",
                                          is_video ? "VID" : "IMG",
                                          display_path,
                                          info->vertical ? "9:16" : "16:9",
                                          info->width, info->height,
                                          format_number(info->duration, 2));
            index_stream << row;
            if (is_video) std::cout << "  " << row;
        }
    }

    if (auto status = write_text(workspace.edit_directory / "media_index.txt", index_stream.str()); !status) {
        return status;
    }
    std::cout << std::format("Indexed {} videos + {} images -> media_index.txt\n", video_count, image_count);

    auto script_path = workspace.edit_directory / to_path(workspace.config.default_script);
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
        if (auto status = write_text(script_path, starter); !status) return status;
        std::cout << std::format("Created -> {}\n", to_utf8(script_path.filename()));
    }
    return {};
}

export Status run_render(const Workspace& workspace, const std::vector<std::string>& arguments) {
    const auto& d = workspace.defaults;
    std::string script_argument = workspace.config.default_script;
    std::string resolution = workspace.defaults.default_resolution;
    std::string codec = "auto";
    int stabilize_override = -1;
    int crf_override = -1;
    int workers = d.workers_x264;
    bool workers_explicit = false;

    for (std::size_t i = 2; i < arguments.size(); ++i) {
        const std::string& arg = arguments[i];
        if (arg == "--resolution" || arg == "-r") {
            if (i + 1 >= arguments.size()) return fail("Missing value for " + arg);
            resolution = arguments[++i];
        } else if (arg == "--stabilize") {
            stabilize_override = 1;
        } else if (arg == "--no-stabilize") {
            stabilize_override = 0;
        } else if (arg == "--codec") {
            if (i + 1 >= arguments.size()) return fail("Missing value for --codec");
            codec = to_lower(arguments[++i]);
            if (codec != "auto" && codec != "x264" && codec != "qsv") {
                return fail("Invalid --codec '" + codec + "' (expected auto, x264, or qsv)");
            }
        } else if (arg == "--crf") {
            if (i + 1 >= arguments.size()) return fail("Missing value for --crf");
            auto parsed = parse_number<int>(arguments[++i], "--crf");
            if (!parsed) return fail(std::move(parsed.error()));
            crf_override = *parsed;
        } else if (arg == "--workers" || arg == "-j") {
            if (i + 1 >= arguments.size()) return fail("Missing value for " + arg);
            auto parsed = parse_number<int>(arguments[++i], "--workers");
            if (!parsed) return fail(std::move(parsed.error()));
            workers = *parsed;
            workers_explicit = true;
        } else if (!arg.empty() && arg[0] == '-') {
            return fail("Unknown option: " + arg);
        } else if (!arg.empty()) {
            script_argument = arg;
        }
    }

    std::error_code error;
    auto script_path = to_path(script_argument);
    if (!std::filesystem::is_regular_file(script_path, error)) {
        script_path = workspace.edit_directory / script_path;
    }

    auto start_clock = std::chrono::steady_clock::now();
    std::string target_name = to_utf8(script_path.stem());
    auto document = load_script(script_path, workspace.config.speakers, d);
    if (!document) return fail(std::move(document.error()));
    if (document->clips.empty()) return fail("Script contains no clips");

    bool portrait = (document->aspect == "9:16");
    auto config = build_render_config(resolution, portrait, stabilize_override, codec, crf_override, workers, d);
    if (!config) return fail(std::move(config.error()));

    if (config->codec == "qsv") {
        if (!has_qsv_encoder()) {
            std::cout << "[Info] h264_qsv unavailable -> using libx264 for all clips\n";
            config->codec = "x264";
        } else if (config->custom_crf) {
            if (has_qsv_icq_encoder()) {
                config->qsv_icq = true;
            } else {
                std::cerr << "[Warning] h264_qsv does not support --crf (ICQ) on this GPU/driver -> using bitrate mode (use --codec x264 for CRF)\n";
            }
        }
    }
    if (!workers_explicit && config->codec == "qsv") {
        config->workers = d.workers_qsv;
    }

    auto cuts_directory = workspace.work_directory / ("cuts_" + config->tag);
    auto audio_directory = workspace.work_directory / "audio_cuts";
    auto build_directory = workspace.work_directory / std::format("build_{}_{}", target_name, config->tag);
    for (const auto& directory : {cuts_directory, audio_directory, build_directory}) {
        std::filesystem::create_directories(directory, error);
    }

    std::cout << std::format("[1/4] {} clips @ {}x{} (stabilize={}, {})...\n",
                             document->clips.size(), config->width, config->height,
                             config->stabilize ? "on" : "off", config->codec) << std::flush;

    std::vector<RenderedClip> rendered(document->clips.size());
    auto video_status = parallel_for(document->clips.size(), config->workers, [&](std::size_t index) -> Status {
        auto result = render_video_clip(workspace, document->clips[index], document->vertical_layout, *config, cuts_directory);
        if (!result) return fail(std::move(result.error()));
        rendered[index] = std::move(*result);
        return {};
    });
    if (!video_status) return video_status;

    std::vector<TimelineEntry> timeline;
    timeline.reserve(document->clips.size());
    std::unordered_map<std::string, std::size_t> index_by_id;
    double cursor = 0.0;
    for (std::size_t i = 0; i < document->clips.size(); ++i) {
        index_by_id[document->clips[i].id] = i;
        double duration = rendered[i].duration;
        timeline.push_back({
            &document->clips[i], rendered[i].video_path, cursor, cursor + duration, duration,
            rendered[i].source_clock_seconds
        });
        cursor += duration;
    }

    std::cout << "[2/4] Audio + Mix...\n" << std::flush;
    std::vector<std::filesystem::path> audio_paths(document->clips.size());
    auto audio_status = parallel_for(document->clips.size(), 4, [&](std::size_t index) -> Status {
        auto result = render_audio_clip(workspace, document->clips[index], rendered[index].has_audio, timeline[index].duration, audio_directory);
        if (!result) return fail(std::move(result.error()));
        audio_paths[index] = std::move(*result);
        return {};
    });
    if (!audio_status) return audio_status;

    std::vector<std::pair<std::size_t, std::filesystem::path>> voiceover_jobs;
    for (std::size_t i = 0; i < document->voiceovers.size(); ++i) {
        const auto& entry = document->voiceovers[i];
        if (!index_by_id.contains(entry.clip_id)) continue;
        auto resolved = workspace.resolve_audio(entry.path);
        if (!resolved) {
            std::cerr << std::format("[Warning] {}\n", resolved.error());
            continue;
        }
        voiceover_jobs.emplace_back(i, std::move(*resolved));
    }

    std::vector<std::filesystem::path> voiceover_paths(voiceover_jobs.size());
    auto voiceover_status = parallel_for(voiceover_jobs.size(), 4, [&](std::size_t job) -> Status {
        const auto& [index, source_path] = voiceover_jobs[job];
        auto result = render_voiceover_clip(workspace, document->voiceovers[index], source_path, audio_directory);
        if (!result) return fail(std::move(result.error()));
        voiceover_paths[job] = std::move(*result);
        return {};
    });
    if (!voiceover_status) return voiceover_status;

    MixSpec mix_spec;
    mix_spec.duration = cursor;
    mix_spec.duck_db = document->audio.duck_db;
    mix_spec.threshold_db = document->audio.threshold_db;
    mix_spec.attack_ms = d.audio_attack_ms;
    mix_spec.release_ms = d.audio_release_ms;
    mix_spec.ceiling_db = d.audio_ceiling_db;
    mix_spec.rms_ms = d.audio_rms_ms;
    mix_spec.lookahead_ms = d.audio_lookahead_ms;

    for (std::size_t i = 0; i < timeline.size(); ++i) {
        if (!audio_paths[i].empty()) {
            mix_spec.clips.push_back({
                AudioBus::Dialogue, to_utf8(audio_paths[i]),
                timeline[i].start, 0.0, timeline[i].duration, 0.0, 0.0, 0.0
            });
        }
        if (timeline[i].clip->mute_music) {
            mix_spec.mutes.push_back({timeline[i].start, timeline[i].end, 120.0});
        }
    }

    for (std::size_t job = 0; job < voiceover_jobs.size(); ++job) {
        const auto& entry = document->voiceovers[voiceover_jobs[job].first];
        std::size_t clip_idx = index_by_id[entry.clip_id];
        bool voiceover_polished = entry.polish && !d.audio_polish_filter.empty();
        mix_spec.clips.push_back({
            AudioBus::Dialogue,
            to_utf8(voiceover_paths[job]),
            timeline[clip_idx].start + std::max(0.0, entry.start),
            voiceover_polished ? 0.0 : entry.source_start,
            voiceover_polished ? 0.0 : entry.duration,
            entry.gain_db,
            entry.fade_in,
            entry.fade_out
        });
    }

    for (const auto& effect : document->sfx) {
        auto found = index_by_id.find(effect.clip_id);
        if (found == index_by_id.end()) continue;
        auto resolved = workspace.resolve_audio(effect.path);
        if (!resolved) {
            std::cerr << std::format("[Warning] {}\n", resolved.error());
            continue;
        }
        mix_spec.clips.push_back({
            AudioBus::Effects,
            to_utf8(*resolved),
            timeline[found->second].start + std::max(0.0, effect.start),
            effect.source_start,
            effect.duration,
            effect.gain_db,
            effect.fade_in,
            effect.fade_out
        });
    }

    for (const auto& track : document->music) {
        auto music_path = workspace.find_music(track.path);
        if (!music_path) {
            std::cerr << std::format("[Warning] Music not found: {}\n", track.path);
            continue;
        }
        if (!index_by_id.contains(track.from_clip_id)) {
            std::cerr << std::format("[Warning] Music start clip '{}' not found (using first clip)\n", track.from_clip_id);
        }
        if (!index_by_id.contains(track.to_clip_id)) {
            std::cerr << std::format("[Warning] Music end clip '{}' not found (using last clip)\n", track.to_clip_id);
        }
        std::size_t from_index = index_by_id.contains(track.from_clip_id) ? index_by_id[track.from_clip_id] : 0;
        std::size_t to_index = std::max(
            from_index, index_by_id.contains(track.to_clip_id) ? index_by_id[track.to_clip_id] : (timeline.size() - 1));
        mix_spec.clips.push_back({
            AudioBus::Music, to_utf8(*music_path),
            timeline[from_index].start, track.source_start,
            std::max(0.5, timeline[to_index].end - timeline[from_index].start),
            track.volume_db, track.fade_in, track.fade_out
        });
    }

    auto mix_wav = build_directory / "mix.wav";
    if (auto status = mix_audio(mix_spec, mix_wav); !status) return status;

    std::cout << "[3/4] ASS/SRT + Concat...\n" << std::flush;
    auto ass_path = build_directory / (target_name + ".ass");
    auto srt_path = config->short_side >= 720
        ? (workspace.output_directory / (target_name + ".srt"))
        : std::filesystem::path{};

    int play_width = config->width >= config->height
        ? int(std::lround(1080.0 * config->width / std::max(1, config->height)))
        : 1080;
    int play_height = config->width >= config->height
        ? 1080
        : int(std::lround(1080.0 * config->height / std::max(1, config->width)));

    auto event_count = write_subtitles(timeline, *document, workspace.config, d, play_width, play_height, ass_path, srt_path);
    if (!event_count) return fail(std::move(event_count.error()));

    std::string concat_manifest;
    for (const auto& entry : timeline) {
        concat_manifest += std::format("file '{}'\n", escape_concat(to_posix(entry.video_path)));
    }
    auto list_path = build_directory / "vlist.txt";
    auto concat_mp4 = build_directory / "concat_v.mp4";
    if (auto status = write_text(list_path, concat_manifest); !status) return status;
    if (auto status = run_checked({
            "ffmpeg", "-nostdin", "-y", "-hide_banner", "-loglevel", "warning",
            "-f", "concat", "-safe", "0", "-i", to_utf8(list_path),
            "-c", "copy", to_utf8(concat_mp4)
        }, {}, "concat"); !status) {
        return status;
    }

    std::cout << "[4/4] Final encode...\n" << std::flush;
    bool standard_1080 = (config->width == 1920 && config->height == 1080) ||
                         (config->width == 1080 && config->height == 1920);
    bool standard_aspect = std::abs(double(std::max(config->width, config->height)) / std::max(1, config->short_side) - 16.0 / 9.0) < 0.02;
    std::string suffix = standard_1080
        ? ""
        : (standard_aspect ? std::format("_{}p", config->short_side)
                           : std::format("_{}x{}", config->width, config->height));

    auto final_output = workspace.output_directory / (target_name + suffix + ".mp4");
    auto final_temp = build_directory / (target_name + suffix + ".tmp.mp4");

    std::vector<std::string> final_command = {
        "ffmpeg", "-nostdin", "-y", "-hide_banner", "-loglevel", "warning",
        "-threads", std::to_string(d.threads_final),
        "-i", to_utf8(concat_mp4), "-i", to_utf8(mix_wav),
        "-vf", "ass=" + escape_filter(to_utf8(ass_path.filename())),
        "-map", "0:v:0", "-map", "1:a:0"
    };
    if (config->loudnorm) {
        final_command.insert(final_command.end(), {"-af", build_loudnorm_filter(mix_wav, d)});
    }
    final_command.insert(final_command.end(), {
        "-c:a", "aac", "-b:a", config->audio_bitrate, "-ar", "48000", "-ac", "2", "-movflags", "+faststart"
    });

    if (auto status = encode_video(final_command, *config, true, final_temp, ass_path.parent_path(), "final"); !status) {
        return status;
    }
    if (auto moved = replace_file(final_temp, final_output); !moved) return moved;

    double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - start_clock).count();
    double megabytes = double(std::filesystem::file_size(final_output, error)) / 1048576.0;
    std::cout << std::format("Done -> {} ({}x{} | {}s | {} MB | {} ASS | {}s)\n",
                             to_utf8(final_output), config->width, config->height,
                             format_number(cursor, 1), format_number(megabytes, 2),
                             *event_count, format_number(elapsed, 1));
    return {};
}

export Status run_mix_audio(const Workspace& workspace, const std::vector<std::string>& arguments) {
    if (arguments.size() < 4) {
        return fail("Usage: engine mix-audio <mix.txt> <output.wav>");
    }

    auto content = read_text(to_path(arguments[2]));
    if (!content) return fail(std::move(content.error()));

    const auto& d = workspace.defaults;
    MixSpec spec;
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
        auto separator = line.find_first_of(" \t");
        if (separator == std::string::npos) continue;

        std::string keyword = to_lower(line.substr(0, separator));
        std::string value = trim(std::string_view(line).substr(separator + 1));
        auto fields = split(value, '|');

        auto parse_optional = [&](std::size_t index, double fallback, std::string_view label) -> Result<double> {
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
            auto start = parse_number<double>(fields[0], location + " mute start");
            auto end = parse_number<double>(fields[1], location + " mute end");
            auto ramp = parse_optional(2, 40.0, "mute ramp");
            if (!start) return fail(std::move(start.error()));
            if (!end) return fail(std::move(end.error()));
            if (!ramp) return fail(std::move(ramp.error()));
            spec.mutes.push_back({*start, *end, *ramp});
        } else if ((keyword == "dialogue" || keyword == "music" || keyword == "sfx") && !fields.empty()) {
            AudioBus bus = (keyword == "dialogue")
                ? AudioBus::Dialogue
                : (keyword == "music" ? AudioBus::Music : AudioBus::Effects);
            auto timeline_start = parse_optional(1, 0.0, "timeline start");
            auto source_start = parse_optional(2, 0.0, "source start");
            auto duration = parse_optional(3, 0.0, "duration");
            auto gain_db = parse_optional(4, 0.0, "gain");
            auto fade_in = parse_optional(5, 0.0, "fade_in");
            auto fade_out = parse_optional(6, 0.0, "fade_out");
            if (!timeline_start) return fail(std::move(timeline_start.error()));
            if (!source_start) return fail(std::move(source_start.error()));
            if (!duration) return fail(std::move(duration.error()));
            if (!gain_db) return fail(std::move(gain_db.error()));
            if (!fade_in) return fail(std::move(fade_in.error()));
            if (!fade_out) return fail(std::move(fade_out.error()));

            spec.clips.push_back({
                bus, fields[0], *timeline_start, *source_start, *duration, *gain_db, *fade_in, *fade_out
            });
        }
    }

    return mix_audio(spec, to_path(arguments[3]));
}
