from pathlib import Path
import shutil
import sys

ROOT = Path(__file__).resolve().parent
BACKUP_DIR = ROOT / "backup_engine_patch_v3"


def backup_file(rel_path: str) -> None:
    src = ROOT / rel_path
    dst = BACKUP_DIR / rel_path
    if not src.is_file() or dst.exists():
        return
    dst.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(src, dst)


def apply_replacements(rel_path: str, patches: list[tuple[str, str, str, str]]) -> bool:
    """Apply a list of (name, marker, old, new) replacements to rel_path."""
    path = ROOT / rel_path
    if not path.is_file():
        print(f"[Error] Khong tim thay file: {rel_path}")
        return False

    raw = path.read_bytes()
    newline = "\r\n" if b"\r\n" in raw else "\n"
    text = raw.decode("utf-8").replace("\r\n", "\n")

    changed = False
    for name, marker, old, new in patches:
        if marker in text:
            print(f"  [Skip] {rel_path} :: {name}")
            continue
        if old not in text:
            print(f"[Error] Khong khop doan '{name}' trong {rel_path}")
            return False
        text = text.replace(old, new, 1)
        changed = True
        print(f"  [Patch] {rel_path} :: {name}")

    if changed:
        backup_file(rel_path)
        path.write_text(text, encoding="utf-8", newline=newline)
    return True


PATCH_RENDER = [
    (
        "encode_signature_qsv_icq",
        "config.qsv_icq ? \"|icq\" : \"\"",
        """    bool landscape = config.width > config.height;
    std::string encode_signature = std::format(
        "{}|{}|{}|{}{}", config.codec, config.preset, config.crf, config.tag,
        config.short_side > 540 ? "|q2" : "");""",
        """    bool landscape = config.width > config.height;
    std::string encode_signature = std::format(
        "{}|{}|{}|{}{}{}",
        config.codec,
        config.preset,
        (config.codec == "qsv" && !config.qsv_icq) ? 0 : config.crf,
        config.tag,
        config.short_side > 540 ? "|q2" : "",
        config.qsv_icq ? "|icq" : "");""",
    ),
    (
        "fix_second_render_cache_miss",
        "gimbal_signature = std::format(\"live|{}|{}\", active_gimbal.cache_key(), nudge_stamp);",
        """            auto config_path = workspace.trf_gimbal_directory / ("w_" + window.key + ".cfg");
            auto trf_path = workspace.trf_gimbal_directory / ("w_" + window.key + ".trf");
            auto nudge_path = workspace.trf_gimbal_directory / ("w_" + window.key + ".nudge");

            auto loaded = load_gimbal_settings(config_path);
            if (!loaded) return fail(std::move(loaded.error()));
            active_gimbal = *loaded;

            std::string trf_stamp = file_fingerprint(trf_path);
            std::string nudge_stamp = file_fingerprint(nudge_path);
            gimbal_signature = std::format("live|{}|{}|{}", active_gimbal.cache_key(), trf_stamp, nudge_stamp);""",
        """            auto config_path = workspace.trf_gimbal_directory / ("w_" + window.key + ".cfg");
            auto nudge_path = workspace.trf_gimbal_directory / ("w_" + window.key + ".nudge");

            auto loaded = load_gimbal_settings(config_path);
            if (!loaded) return fail(std::move(loaded.error()));
            active_gimbal = *loaded;

            std::string nudge_stamp = file_fingerprint(nudge_path);
            gimbal_signature = std::format("live|{}|{}", active_gimbal.cache_key(), nudge_stamp);""",
    ),
    (
        "window_mp4_hash_qsv_icq",
        "win_config.qsv_icq ? \"|icq\" : \"\"",
        """            window_mp4 = window_directory / std::format(
                "w_{}_{}.mp4", sub_key,
                hash12(std::format("v3|{}|{}|{}|{}|{}|{}x{}",
                                   source_stamp, active_trf_stamp, active_gimbal.cache_key(),
                                   win_config.codec, win_config.crf,
                                   win_config.width, win_config.height)));""",
        """            window_mp4 = window_directory / std::format(
                "w_{}_{}.mp4", sub_key,
                hash12(std::format("v3|{}|{}|{}|{}|{}|{}x{}{}",
                                   source_stamp, active_trf_stamp, active_gimbal.cache_key(),
                                   win_config.codec,
                                   (win_config.codec == "qsv" && !win_config.qsv_icq) ? 0 : win_config.crf,
                                   win_config.width, win_config.height,
                                   win_config.qsv_icq ? "|icq" : "")));""",
    ),
    (
        "qsv_icq_probe_on_custom_crf",
        "has_qsv_icq_encoder()",
        """    if (config->codec == "qsv" && !has_qsv_encoder()) {
        std::cout << "[Info] h264_qsv unavailable -> using libx264 for all clips\\n";
        config->codec = "x264";
    }""",
        """    if (config->codec == "qsv") {
        if (!has_qsv_encoder()) {
            std::cout << "[Info] h264_qsv unavailable -> using libx264 for all clips\\n";
            config->codec = "x264";
        } else if (config->custom_crf) {
            if (has_qsv_icq_encoder()) {
                config->qsv_icq = true;
            } else {
                std::cerr << "[Warning] h264_qsv does not support --crf (ICQ) on this GPU/driver -> using bitrate mode (use --codec x264 for CRF)\\n";
            }
        }
    }""",
    ),
    (
        "dedup_voiceover_warning",
        "if (!index_by_id.contains(entry.clip_id)) continue;",
        """        if (!index_by_id.contains(entry.clip_id)) {
            std::cerr << std::format("[Warning] Voiceover references unknown clip '{}'\\n", entry.clip_id);
            continue;
        }""",
        """        if (!index_by_id.contains(entry.clip_id)) continue;""",
    ),
    (
        "dedup_sfx_warning",
        "if (found == index_by_id.end()) continue;",
        """        if (found == index_by_id.end()) {
            std::cerr << std::format("[Warning] Sfx references unknown clip '{}'\\n", effect.clip_id);
            continue;
        }""",
        """        if (found == index_by_id.end()) continue;""",
    ),
]


PATCH_PROJECT = [
    (
        "render_config_qsv_icq_flags",
        "bool qsv_icq = false;",
        """export struct RenderConfig {
    int width = 640;
    int height = 360;
    int short_side = 360;
    int crf = 24;
    int workers = 4;
    bool stabilize = true;
    bool loudnorm = false;
    std::string codec = "x264";
    std::string preset = "ultrafast";
    std::string audio_bitrate = "128k";
    std::string tag;
};""",
        """export struct RenderConfig {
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
};""",
    ),
    (
        "fix_jpeg_exif_overflow",
        "std::size_t ifd_offset = read_u32(4);",
        """                std::uint32_t ifd_offset = read_u32(4);
                if (ifd_offset + 2 <= tiff_size) {
                    std::uint16_t entry_count = read_u16(ifd_offset);
                    for (std::uint16_t i = 0; i < entry_count && ifd_offset + 2 + (i + 1) * 12 <= tiff_size; ++i) {
                        std::size_t entry = ifd_offset + 2 + std::size_t(i) * 12;
                        if (read_u16(entry) == 0x0112) return read_u16(entry + 8);
                    }
                }""",
        """                std::size_t ifd_offset = read_u32(4);
                if (ifd_offset <= tiff_size && tiff_size - ifd_offset >= 2) {
                    std::uint16_t entry_count = read_u16(ifd_offset);
                    for (std::uint16_t i = 0; i < entry_count; ++i) {
                        std::size_t entry = ifd_offset + 2 + std::size_t(i) * 12;
                        if (entry > tiff_size || tiff_size - entry < 12) break;
                        if (read_u16(entry) == 0x0112) return read_u16(entry + 8);
                    }
                }""",
    ),
    (
        "track_custom_crf",
        "config.custom_crf = true;",
        """    if (crf_override > 0) config.crf = crf_override;""",
        """    if (crf_override > 0) {
        config.crf = crf_override;
        config.custom_crf = true;
    }""",
    ),
    (
        "qsv_icq_probe_and_encode",
        "export bool has_qsv_icq_encoder()",
        """export bool has_qsv_encoder() {
    std::string output;
    auto code = run_process({
        "ffmpeg", "-nostdin", "-y", "-hide_banner", "-loglevel", "error",
        "-f", "lavfi", "-i", "color=c=black:s=128x128:r=30:d=0.04",
        "-frames:v", "1", "-c:v", "h264_qsv", "-pix_fmt", "nv12", "-f", "null", "-"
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
            "-preset", "medium",
            "-pix_fmt", "nv12",
            "-fps_mode", "cfr", "-r", "30",
            "-video_track_timescale", "30000",
            to_utf8(output_path)
        });
    } else {""",
        """export bool has_qsv_encoder() {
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
    } else {""",
    ),
]


PATCH_GIMBAL = [
    (
        "raw_trf_check_source_mtime",
        "if (!src_err && !trf_err && src_time <= trf_time) return output_path;",
        """    auto output_path = workspace.trf_raw_directory / ("w_" + window.key + ".trf");
    if (is_valid_file(output_path, 500)) return output_path;""",
        """    auto output_path = workspace.trf_raw_directory / ("w_" + window.key + ".trf");
    if (is_valid_file(output_path, 500)) {
        std::error_code src_err, trf_err;
        auto src_time = std::filesystem::last_write_time(source, src_err);
        auto trf_time = std::filesystem::last_write_time(output_path, trf_err);
        if (!src_err && !trf_err && src_time <= trf_time) return output_path;
    }""",
    ),
]


PATCH_LIVE = [
    (
        "needs_redraw_field",
        "bool needs_redraw = true;",
        """    bool dirty = true;
    bool unsaved = false;
    bool confirm_quit = false;""",
        """    bool dirty = true;
    bool unsaved = false;
    bool confirm_quit = false;
    bool needs_redraw = true;""",
    ),
    (
        "window_proc_redraw_triggers",
        "if (message == WM_PAINT)",
        """    auto* session = reinterpret_cast<LiveSession*>(GetWindowLongPtrW(window_handle, GWLP_USERDATA));
    if (message == WM_CLOSE) {
        if (session && session->unsaved && !session->confirm_quit) {
            session->confirm_quit = true;
            session->note = "UNSAVED! S=save, ESC/X again=quit";
            return 0;
        }
        PostQuitMessage(0);
        return 0;
    }
    if (message == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    if (message == WM_KEYDOWN && session) {
        bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        std::size_t step = shift ? 15 : 1;
        if (wparam != VK_ESCAPE) session->confirm_quit = false;
        session->note.clear();""",
        """    auto* session = reinterpret_cast<LiveSession*>(GetWindowLongPtrW(window_handle, GWLP_USERDATA));
    if (message == WM_PAINT) {
        PAINTSTRUCT paint{};
        BeginPaint(window_handle, &paint);
        EndPaint(window_handle, &paint);
        if (session) session->needs_redraw = true;
        return 0;
    }
    if (message == WM_SIZE) {
        if (session) session->needs_redraw = true;
        return DefWindowProcW(window_handle, message, wparam, lparam);
    }
    if (message == WM_CLOSE) {
        if (session && session->unsaved && !session->confirm_quit) {
            session->confirm_quit = true;
            session->note = "UNSAVED! S=save, ESC/X again=quit";
            session->needs_redraw = true;
            return 0;
        }
        PostQuitMessage(0);
        return 0;
    }
    if (message == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    if (message == WM_KEYDOWN && session) {
        bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        std::size_t step = shift ? 15 : 1;
        if (wparam != VK_ESCAPE) session->confirm_quit = false;
        session->note.clear();
        session->needs_redraw = true;""",
    ),
    (
        "event_driven_idle_loop",
        "MsgWaitForMultipleObjects(",
        """    while (running) {
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            if (message.message == WM_QUIT) {
                running = false;
                break;
            }
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        if (!running) break;

        if (session.dirty) {
            session.trajectory = solve_trajectory(session.trf, session.gimbal,
                                                  &session.nudge_x, &session.nudge_y, &session.nudge_angle);
            session.dirty = false;
        }

        auto now = std::chrono::steady_clock::now();
        if (session.playing) {
            if (now - next_tick >= FrameStep) {
                session.current_frame = (session.current_frame + 1) % session.frame_count;
                next_tick += FrameStep;
                if (now - next_tick > FrameStep * 4) next_tick = now;
            }
        } else {
            next_tick = now;
        }

        if (uploaded_frame != session.current_frame) {""",
        """    while (running) {
        if (!session.playing && !session.dirty && !session.needs_redraw) {
            if (!WaitMessage()) break;
        }

        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            if (message.message == WM_QUIT) {
                running = false;
                break;
            }
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        if (!running) break;

        if (session.dirty) {
            session.trajectory = solve_trajectory(session.trf, session.gimbal,
                                                  &session.nudge_x, &session.nudge_y, &session.nudge_angle);
            session.dirty = false;
            session.needs_redraw = true;
        }

        auto now = std::chrono::steady_clock::now();
        if (session.playing) {
            if (now - next_tick >= FrameStep) {
                session.current_frame = (session.current_frame + 1) % session.frame_count;
                next_tick += FrameStep;
                if (now - next_tick > FrameStep * 4) next_tick = now;
                session.needs_redraw = true;
            }
        } else {
            next_tick = now;
        }

        if (!session.needs_redraw) {
            if (session.playing) {
                auto remaining_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                    next_tick + FrameStep - now).count();
                DWORD wait_ms = DWORD(std::clamp<long long>(remaining_ms, 1, 16));
                MsgWaitForMultipleObjects(0, nullptr, FALSE, wait_ms, QS_ALLINPUT);
            }
            continue;
        }
        session.needs_redraw = false;

        if (uploaded_frame != session.current_frame) {""",
    ),
    (
        "remove_unconditional_sleep",
        "            last_title = std::move(title);\n        }\n    }",
        """        if (title != last_title) {
            SetWindowTextW(window_handle, to_wide(title).c_str());
            last_title = std::move(title);
        }
        Sleep(4);
    }""",
        """        if (title != last_title) {
            SetWindowTextW(window_handle, to_wide(title).c_str());
            last_title = std::move(title);
        }
    }""",
    ),
]


PATCH_SCRIPT = [
    (
        "validate_positive_speed",
        "clip speed must be greater than 0",
        """                if (options.contains("speed")) {
                    auto parsed = parse_number<double>(options["speed"], location + " speed");
                    if (!parsed) return fail(std::move(parsed.error()));
                    clip.speed = *parsed;
                }""",
        """                if (options.contains("speed")) {
                    auto parsed = parse_number<double>(options["speed"], location + " speed");
                    if (!parsed) return fail(std::move(parsed.error()));
                    if (*parsed <= 0.0) {
                        return fail(std::format("{}: clip speed must be greater than 0", location));
                    }
                    clip.speed = *parsed;
                }""",
    ),
]


def main() -> int:
    if not (ROOT / "src/main.cpp").is_file():
        print("[Error] Hay dat apply_v3.py vao thu muc edit/ chua build.bat va src/.")
        return 1

    targets = [
        ("src/app/render.cppm", PATCH_RENDER),
        ("src/media/project.cppm", PATCH_PROJECT),
        ("src/media/gimbal.cppm", PATCH_GIMBAL),
        ("src/preview/live.cppm", PATCH_LIVE),
        ("src/app/script.cppm", PATCH_SCRIPT),
    ]

    for rel_path, patches in targets:
        print(f"[File] {rel_path}")
        if not apply_replacements(rel_path, patches):
            return 1

    print(f"\n[Done] Hoan tat. Ban truoc khi patch v3 duoc sao luu tai: {BACKUP_DIR}")
    print("Tiep theo hay chay: build.bat clean && build.bat")
    return 0


if __name__ == "__main__":
    sys.exit(main())