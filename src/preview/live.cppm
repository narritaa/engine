export module preview.live;

import std;
import core.text;
import core.system;
import media.project;
import media.gimbal;
import preview.backend;

constexpr double radians_to_degrees = 180.0 / std::numbers::pi;

struct live_session {
    const workspace* ws = nullptr;
    std::filesystem::path trf_output;
    std::filesystem::path config_output;
    std::filesystem::path nudge_output;
    motion_window window;
    media_info media;
    trf_data trf;
    gimbal_settings gimbal;
    trajectory traj;
    std::vector<double> nudge_x;
    std::vector<double> nudge_y;
    std::vector<double> nudge_angle;
    std::vector<std::uint8_t> rgba_frames;
    int preview_width = 0;
    int preview_height = 0;
    int frame_offset = 0;
    std::size_t frame_count = 0;
    std::size_t current_frame = 0;
    bool playing = true;
    bool show_raw = false;
    bool show_grid = false;
    bool dirty = true;
    bool unsaved = false;
    bool confirm_quit = false;
    bool needs_redraw = true;
    std::string note;

    void apply_nudge(double dx, double dy, double da, bool apply_all) {
        if (apply_all) {
            for (std::size_t i = 0; i < nudge_x.size(); ++i) {
                nudge_x[i] += dx;
                nudge_y[i] += dy;
                nudge_angle[i] += da;
            }
        } else {
            int radius = ws ? ws->defaults.live_nudge_radius : 25;
            double sigma2 = ws ? std::max(1.0, ws->defaults.live_nudge_sigma2) : 200.0;
            int center = frame_offset + int(current_frame);
            for (int offset = -radius; offset <= radius; ++offset) {
                int idx = center + offset;
                if (idx >= 0 && idx < int(nudge_x.size())) {
                    double weight = std::exp(-double(offset * offset) / sigma2);
                    nudge_x[std::size_t(idx)] += dx * weight;
                    nudge_y[std::size_t(idx)] += dy * weight;
                    nudge_angle[std::size_t(idx)] += da * weight;
                }
            }
        }
        dirty = true;
        unsaved = true;
        confirm_quit = false;
    }

    void save() {
        if (dirty) {
            traj = solve_trajectory(trf, gimbal, &nudge_x, &nudge_y, &nudge_angle);
            dirty = false;
        }

        // Write nudge & config before TRF so TRF always has the newest mtime.
        if (auto st = save_nudge(nudge_output, nudge_x, nudge_y, nudge_angle); !st) {
            note = "SAVE FAILED";
            emit(diag_level::error, "{}", st.error());
            return;
        }

        std::string config_text = std::format(
            "radius={} shift={} angle={} strength={} zoom={}\n",
            gimbal.radius,
            format_number(gimbal.max_shift, 1),
            format_number(gimbal.max_angle, 3),
            format_number(gimbal.strength, 2),
            format_number(gimbal.zoom, 1));
        if (auto st = write_text(config_output, config_text); !st) {
            note = "SAVE FAILED";
            emit(diag_level::error, "{}", st.error());
            return;
        }

        if (auto st = save_trf(trf, traj, trf_output); !st) {
            note = "SAVE FAILED";
            emit(diag_level::error, "{}", st.error());
            return;
        }

        std::error_code dir_err;
        for (const auto& directory : std::filesystem::directory_iterator(ws->work_directory, dir_err)) {
            std::error_code entry_err;
            if (!directory.is_directory(entry_err)) continue;
            if (!filesystem::utf8(directory.path().filename()).starts_with("win_")) continue;
            for (const auto& entry : std::filesystem::directory_iterator(directory.path(), entry_err)) {
                if (filesystem::utf8(entry.path().filename()).starts_with("w_" + window.key)) {
                    std::error_code rm_err;
                    std::filesystem::remove(entry.path(), rm_err);
                }
            }
        }

        unsaved = false;
        confirm_quit = false;
        note = "SAVED";
        emit(diag_level::ok, "Saved {} ({})", filesystem::utf8(trf_output.filename()), trim(config_text));
    }

    bool handle_key(key_code key, bool shift) {
        std::size_t step = shift ? 15 : 1;
        if (key != key_code::escape) confirm_quit = false;
        note.clear();
        needs_redraw = true;

        switch (key) {
            case key_code::escape:
                if (unsaved && !confirm_quit) {
                    confirm_quit = true;
                    note = "UNSAVED! S=save, ESC/X again=quit";
                    return true;
                }
                return false;
            case key_code::space:
                playing = !playing;
                break;
            case key_code::left:
                playing = false;
                current_frame = (current_frame + frame_count - step % frame_count) % frame_count;
                break;
            case key_code::right:
                playing = false;
                current_frame = (current_frame + step) % frame_count;
                break;
            case key_code::q:
                gimbal.radius = std::max(3, gimbal.radius - (shift ? 15 : 5));
                dirty = true; unsaved = true;
                break;
            case key_code::w:
                gimbal.radius = std::min(300, gimbal.radius + (shift ? 15 : 5));
                dirty = true; unsaved = true;
                break;
            case key_code::a:
                gimbal.max_shift = std::max(10.0, gimbal.max_shift - (shift ? 30.0 : 10.0));
                dirty = true; unsaved = true;
                break;
            case key_code::d:
                gimbal.max_shift = std::min(500.0, gimbal.max_shift + (shift ? 30.0 : 10.0));
                dirty = true; unsaved = true;
                break;
            case key_code::z:
                gimbal.max_angle = std::max(0.01, gimbal.max_angle - 0.01);
                dirty = true; unsaved = true;
                break;
            case key_code::c:
                gimbal.max_angle = std::min(0.40, gimbal.max_angle + 0.01);
                dirty = true; unsaved = true;
                break;
            case key_code::e:
                gimbal.strength = std::max(0.0, gimbal.strength - 0.05);
                dirty = true; unsaved = true;
                break;
            case key_code::r:
                gimbal.strength = std::min(1.5, gimbal.strength + 0.05);
                dirty = true; unsaved = true;
                break;
            case key_code::minus:
                gimbal.zoom = std::max(0.0, gimbal.zoom - 1.0);
                unsaved = true;
                break;
            case key_code::plus:
                gimbal.zoom = std::min(40.0, gimbal.zoom + 1.0);
                unsaved = true;
                break;
            case key_code::b:
                show_raw = !show_raw;
                break;
            case key_code::g:
                show_grid = !show_grid;
                break;
            case key_code::j:
                apply_nudge(ws->defaults.live_nudge_xy_step, 0.0, 0.0, shift);
                break;
            case key_code::l:
                apply_nudge(-ws->defaults.live_nudge_xy_step, 0.0, 0.0, shift);
                break;
            case key_code::i:
                apply_nudge(0.0, ws->defaults.live_nudge_xy_step, 0.0, shift);
                break;
            case key_code::k:
                apply_nudge(0.0, -ws->defaults.live_nudge_xy_step, 0.0, shift);
                break;
            case key_code::u:
                apply_nudge(0.0, 0.0, ws->defaults.live_nudge_angle_step, shift);
                break;
            case key_code::o:
                apply_nudge(0.0, 0.0, -ws->defaults.live_nudge_angle_step, shift);
                break;
            case key_code::digit_0:
                std::ranges::fill(nudge_x, 0.0);
                std::ranges::fill(nudge_y, 0.0);
                std::ranges::fill(nudge_angle, 0.0);
                dirty = true; unsaved = true;
                note = "RESET";
                break;
            case key_code::s:
                save();
                break;
            case key_code::none:
                break;
        }
        return true;
    }
};

export status run_live(const workspace& ws, const std::vector<std::string>& arguments) {
    if (arguments.size() < 5) {
        return fail("Usage: engine live <video> <start> <end> [--resolution 360p] [--backend auto|d3d11|gl]");
    }

    auto source = ws.resolve_media(arguments[2]);
    if (!source) return fail(std::move(source.error()));

    auto start_time = parse_number<double>(arguments[3], "live start");
    auto end_time = parse_number<double>(arguments[4], "live end");
    if (!start_time) return fail(std::move(start_time.error()));
    if (!end_time) return fail(std::move(end_time.error()));
    if (*start_time < 0.0) return fail("Start time cannot be negative");
    if (*end_time <= *start_time) return fail("End time must be greater than start time");

    const auto& d = ws.defaults;
    const int fps = std::clamp(d.fps, 1, 240);
    const auto frame_step = std::chrono::microseconds(std::llround(1000000.0 / double(fps)));
    const std::uint64_t max_preview_bytes = std::uint64_t(std::max(64, d.live_max_ram_mb)) << 20;

    int preview_side = std::clamp(d.live_resolution, 120, 720);
    auto backend = parse_graphics_backend(d.live_backend);
    if (!backend) return fail(std::move(backend.error()));

    for (std::size_t i = 5; i < arguments.size(); ++i) {
        const std::string& arg = arguments[i];
        if (arg == "--resolution" || arg == "-r") {
            if (i + 1 >= arguments.size()) return fail("Missing value for {}", arg);
            std::string value = to_lower(arguments[++i]);
            if (value.ends_with('p')) value.pop_back();
            auto parsed = parse_number<int>(value, "--resolution");
            if (!parsed) return fail(std::move(parsed.error()));
            preview_side = std::clamp(*parsed, 120, 720);
        } else if (arg == "--backend") {
            if (i + 1 >= arguments.size()) return fail("Missing value for --backend");
            backend = parse_graphics_backend(arguments[++i]);
            if (!backend) return fail(std::move(backend.error()));
        } else if (!arg.empty() && arg[0] == '-') {
            return fail("Unknown option: {}", arg);
        } else {
            return fail("Unexpected argument: {}", arg);
        }
    }

    auto media = probe_media(*source);
    if (!media) return fail(std::move(media.error()));

    double effective_end = *end_time;
    if (media->duration > 0.0) {
        if (*start_time >= media->duration) {
            return fail("Start time ({}s) exceeds media duration ({}s)",
                        format_number(*start_time, 2), format_number(media->duration, 2));
        }
        effective_end = std::min(*end_time, media->duration);
        if (effective_end <= *start_time) return fail("End time must be greater than start time");
    }

    motion_window window{};
    if (media->duration > 0.0) {
        window = compute_motion_window(ws, *source, *start_time, effective_end, media->duration);
    } else {
        auto computed = compute_motion_window(ws, *source, *start_time, effective_end);
        if (!computed) return fail(std::move(computed.error()));
        window = std::move(*computed);
    }

    auto raw_trf = ensure_raw_trf(ws, *source, window);
    if (!raw_trf) return fail(std::move(raw_trf.error()));

    live_session session;
    session.ws = &ws;
    session.media = *media;
    session.window = window;
    session.trf_output = ws.trf_gimbal_directory / ("w_" + window.key + ".trf");
    session.config_output = ws.trf_gimbal_directory / ("w_" + window.key + ".cfg");
    session.nudge_output = ws.trf_gimbal_directory / ("w_" + window.key + ".nudge");

    auto loaded_settings = load_gimbal_settings(session.config_output, default_gimbal_settings(d));
    if (!loaded_settings) return fail(std::move(loaded_settings.error()));
    session.gimbal = *loaded_settings;

    auto loaded_trf = load_trf(*raw_trf, media->width, media->height);
    if (!loaded_trf) return fail(std::move(loaded_trf.error()));
    session.trf = std::move(*loaded_trf);

    bool loaded_nudge = load_nudge(session.nudge_output, session.trf.x.size(),
                                   session.nudge_x, session.nudge_y, session.nudge_angle);

    double relative_start = std::max(0.0, *start_time - window.decode_start);
    session.frame_offset = std::max(0, int(std::lround(relative_start * double(fps))));
    double aspect = double(media->width) / std::max(1, media->height);

    auto apply_preview_size = [&](int side) {
        session.preview_width = media->vertical ? even_size(side) : even_size(int(std::lround(side * aspect)));
        session.preview_height = media->vertical ? even_size(int(std::lround(side / aspect))) : even_size(side);
    };
    apply_preview_size(preview_side);

    while (preview_side > 120 &&
           std::uint64_t(std::ceil((effective_end - *start_time) * double(fps))) *
           std::uint64_t(session.preview_width) * std::uint64_t(session.preview_height) * 4ULL > max_preview_bytes) {
        preview_side = std::max(120, preview_side - 60);
        apply_preview_size(preview_side);
    }

    // Decode from the exact window anchor used by vidstabdetect to prevent VFR frame drift.
    std::string filter = std::format(
        "fps={},trim=start={}:duration={},setpts=PTS-STARTPTS,scale={}:{}:flags={}",
        fps, format_number(relative_start), format_number(effective_end - *start_time),
        session.preview_width, session.preview_height, d.scale_flags_low);

    auto decoded_rgba = capture_bytes({
        "ffmpeg", "-v", "error", "-nostdin",
        "-ss", format_number(window.decode_start),
        "-t", format_number(window.decode_duration),
        "-i", filesystem::utf8(*source),
        "-vf", filter,
        "-f", "rawvideo", "-pix_fmt", "rgba", "pipe:1"
    });
    if (!decoded_rgba) return fail("Preview decode failed: {}", decoded_rgba.error());

    session.rgba_frames = std::move(*decoded_rgba);
    std::size_t frame_bytes = std::size_t(session.preview_width) * std::size_t(session.preview_height) * 4;
    session.frame_count = session.rgba_frames.size() / frame_bytes;
    if (session.frame_count == 0) return fail("Preview decoded 0 frames");

    int win_w = media->vertical ? d.live_window_width_portrait : d.live_window_width_landscape;
    int win_h = int(std::lround(win_w / aspect));
    if (win_h > d.live_window_max_height) {
        win_h = d.live_window_max_height;
        win_w = int(std::lround(win_h * aspect));
    }

    timer high_res_timer;
    auto win = preview_window::create(win_w, win_h, session.preview_width, session.preview_height, "Live", *backend);
    if (!win) return fail(std::move(win.error()));

    emit(diag_level::info,
         "[Live/{}] {} frames ({}x{}){} | Space/Arrows | Q/W radius | A/D shift | Z/C angle | E/R strength | -/+ zoom | B raw | G grid | IJKL/UO nudge (+Shift all) | 0 reset | S save",
         win->backend_name(), session.frame_count, session.preview_width, session.preview_height,
         loaded_nudge ? " [loaded nudges]" : "");

    win->upload_rgba(std::span<const std::uint8_t>(session.rgba_frames.data(), frame_bytes));
    std::size_t uploaded_frame = 0;
    auto next_tick = std::chrono::steady_clock::now();
    std::vector<preview_event> events;
    bool running = true;

    while (running) {
        if (!session.playing && !session.dirty && !session.needs_redraw) {
            if (!win->wait_event(std::nullopt)) break;
        }

        if (!win->poll_events(events)) break;
        for (const auto& ev : events) {
            if (ev.kind == event_kind::redraw) {
                session.needs_redraw = true;
            } else if (ev.kind == event_kind::close) {
                if (session.unsaved && !session.confirm_quit) {
                    session.confirm_quit = true;
                    session.note = "UNSAVED! S=save, ESC/X again=quit";
                    session.needs_redraw = true;
                } else {
                    running = false;
                }
            } else if (ev.kind == event_kind::key_down) {
                if (!session.handle_key(ev.key, ev.shift)) running = false;
            }
        }
        if (!running) break;

        if (session.dirty) {
            session.traj = solve_trajectory(session.trf, session.gimbal,
                                            &session.nudge_x, &session.nudge_y, &session.nudge_angle);
            session.dirty = false;
            session.needs_redraw = true;
        }

        auto now = std::chrono::steady_clock::now();
        if (session.playing) {
            if (now - next_tick >= frame_step) {
                session.current_frame = (session.current_frame + 1) % session.frame_count;
                next_tick += frame_step;
                if (now - next_tick > frame_step * 4) next_tick = now;
                session.needs_redraw = true;
            }
        } else {
            next_tick = now;
        }

        if (!session.needs_redraw) {
            if (session.playing) {
                auto rem = std::chrono::duration_cast<std::chrono::milliseconds>(next_tick + frame_step - now);
                win->wait_event(rem);
            }
            continue;
        }
        session.needs_redraw = false;

        if (uploaded_frame != session.current_frame) {
            win->upload_rgba(std::span<const std::uint8_t>(
                session.rgba_frames.data() + session.current_frame * frame_bytes, frame_bytes));
            uploaded_frame = session.current_frame;
        }

        frame_transform xf;
        xf.show_grid = session.show_grid;
        if (!session.show_raw && session.trf.valid && !session.traj.shift_x.empty()) {
            std::size_t idx = std::min(session.traj.shift_x.size() - 1,
                                       std::size_t(session.frame_offset) + session.current_frame);
            xf.stabilized = true;
            xf.scale = 1.0 + session.gimbal.zoom / 100.0;
            xf.shift_x_norm = session.traj.shift_x[idx] / std::max(1, media->width);
            xf.shift_y_norm = session.traj.shift_y[idx] / std::max(1, media->height);
            xf.angle_deg = session.traj.shift_angle[idx] * radians_to_degrees;
        }

        win->render(aspect, xf);
        win->set_title(std::format(
            "Live{} [{}] {}/{} | {} | radius={} shift={} angle={} strength={} zoom={}%{}",
            session.unsaved ? "*" : "",
            session.playing ? "Play" : "Pause",
            session.current_frame + 1, session.frame_count,
            session.show_raw ? "Raw" : "Stabilized",
            session.gimbal.radius,
            format_number(session.gimbal.max_shift, 0),
            format_number(session.gimbal.max_angle, 2),
            format_number(session.gimbal.strength, 2),
            format_number(session.gimbal.zoom, 0),
            session.note.empty() ? "" : (" | " + session.note)));
    }

    return {};
}
