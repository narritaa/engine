module;

#include <stdlib.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <GL/gl.h>

export module preview.live;

import std;
import core.text;
import core.system;
import media.project;
import media.gimbal;

constexpr double RadiansToDegrees = 180.0 / std::numbers::pi;

int next_power_of_two(int value) {
    int power = 1;
    while (power < value) power <<= 1;
    return power;
}

struct TimerPeriodGuard {
    TimerPeriodGuard() { timeBeginPeriod(1); }
    ~TimerPeriodGuard() { timeEndPeriod(1); }
};

struct LiveSession {
    const Workspace* workspace = nullptr;
    std::filesystem::path trf_output;
    std::filesystem::path config_output;
    std::filesystem::path nudge_output;
    MotionWindow window;
    MediaInfo media;
    TrfData trf;
    GimbalSettings gimbal;
    Trajectory trajectory;
    std::vector<double> nudge_x;
    std::vector<double> nudge_y;
    std::vector<double> nudge_angle;
    std::vector<std::uint8_t> rgb_frames;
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

    void apply_nudge(double delta_x, double delta_y, double delta_angle, bool apply_all) {
        if (apply_all) {
            for (std::size_t i = 0; i < nudge_x.size(); ++i) {
                nudge_x[i] += delta_x;
                nudge_y[i] += delta_y;
                nudge_angle[i] += delta_angle;
            }
        } else {
            int radius = workspace ? workspace->defaults.live_nudge_radius : 25;
            double sigma2 = workspace ? std::max(1.0, workspace->defaults.live_nudge_sigma2) : 200.0;
            int center = frame_offset + int(current_frame);
            for (int offset = -radius; offset <= radius; ++offset) {
                int index = center + offset;
                if (index >= 0 && index < int(nudge_x.size())) {
                    double weight = std::exp(-double(offset * offset) / sigma2);
                    nudge_x[std::size_t(index)] += delta_x * weight;
                    nudge_y[std::size_t(index)] += delta_y * weight;
                    nudge_angle[std::size_t(index)] += delta_angle * weight;
                }
            }
        }
        dirty = true;
        unsaved = true;
        confirm_quit = false;
    }

    void save() {
        if (dirty) {
            trajectory = solve_trajectory(trf, gimbal, &nudge_x, &nudge_y, &nudge_angle);
            dirty = false;
        }

        // Write nudge & config before TRF so TRF always has the newest mtime.
        if (auto status = save_nudge(nudge_output, nudge_x, nudge_y, nudge_angle); !status) {
            note = "SAVE FAILED";
            std::cerr << "[Error] " << status.error() << "\n";
            return;
        }

        std::string config_text = std::format(
            "radius={} shift={} angle={} strength={} zoom={}\n",
            gimbal.radius,
            format_number(gimbal.max_shift, 1),
            format_number(gimbal.max_angle, 3),
            format_number(gimbal.strength, 2),
            format_number(gimbal.zoom, 1));
        if (auto status = write_text(config_output, config_text); !status) {
            note = "SAVE FAILED";
            std::cerr << "[Error] " << status.error() << "\n";
            return;
        }

        if (auto status = save_trf(trf, trajectory, trf_output); !status) {
            note = "SAVE FAILED";
            std::cerr << "[Error] " << status.error() << "\n";
            return;
        }

        std::error_code error;
        for (const auto& directory : std::filesystem::directory_iterator(workspace->work_directory, error)) {
            if (!directory.is_directory(error)) continue;
            if (!to_utf8(directory.path().filename()).starts_with("win_")) continue;
            for (const auto& entry : std::filesystem::directory_iterator(directory.path(), error)) {
                if (to_utf8(entry.path().filename()).starts_with("w_" + window.key)) {
                    std::filesystem::remove(entry.path(), error);
                }
            }
        }

        unsaved = false;
        confirm_quit = false;
        note = "SAVED";
        std::cout << std::format("[Live] Saved {} ({})\n", to_utf8(trf_output.filename()), trim(config_text));
    }
};

LRESULT CALLBACK live_window_proc(HWND window_handle, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_NCCREATE) {
        auto* create = reinterpret_cast<const CREATESTRUCTW*>(lparam);
        SetWindowLongPtrW(window_handle, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
        return DefWindowProcW(window_handle, message, wparam, lparam);
    }

    auto* session = reinterpret_cast<LiveSession*>(GetWindowLongPtrW(window_handle, GWLP_USERDATA));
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
        session->needs_redraw = true;

        switch (wparam) {
            case VK_ESCAPE:
                if (session->unsaved && !session->confirm_quit) {
                    session->confirm_quit = true;
                    session->note = "UNSAVED! S=save, ESC/X again=quit";
                } else {
                    PostQuitMessage(0);
                }
                break;
            case VK_SPACE:
                session->playing = !session->playing;
                break;
            case VK_LEFT:
                session->playing = false;
                session->current_frame =
                    (session->current_frame + session->frame_count - step % session->frame_count) %
                    session->frame_count;
                break;
            case VK_RIGHT:
                session->playing = false;
                session->current_frame =
                    (session->current_frame + step) % session->frame_count;
                break;
            case 'Q':
                session->gimbal.radius = std::max(3, session->gimbal.radius - (shift ? 15 : 5));
                session->dirty = true;
                session->unsaved = true;
                break;
            case 'W':
                session->gimbal.radius = std::min(300, session->gimbal.radius + (shift ? 15 : 5));
                session->dirty = true;
                session->unsaved = true;
                break;
            case 'A':
                session->gimbal.max_shift = std::max(10.0, session->gimbal.max_shift - (shift ? 30.0 : 10.0));
                session->dirty = true;
                session->unsaved = true;
                break;
            case 'D':
                session->gimbal.max_shift = std::min(500.0, session->gimbal.max_shift + (shift ? 30.0 : 10.0));
                session->dirty = true;
                session->unsaved = true;
                break;
            case 'Z':
                session->gimbal.max_angle = std::max(0.01, session->gimbal.max_angle - 0.01);
                session->dirty = true;
                session->unsaved = true;
                break;
            case 'C':
                session->gimbal.max_angle = std::min(0.40, session->gimbal.max_angle + 0.01);
                session->dirty = true;
                session->unsaved = true;
                break;
            case 'E':
                session->gimbal.strength = std::max(0.0, session->gimbal.strength - 0.05);
                session->dirty = true;
                session->unsaved = true;
                break;
            case 'R':
                session->gimbal.strength = std::min(1.5, session->gimbal.strength + 0.05);
                session->dirty = true;
                session->unsaved = true;
                break;
            case VK_OEM_MINUS:
            case VK_SUBTRACT:
                session->gimbal.zoom = std::max(0.0, session->gimbal.zoom - 1.0);
                session->unsaved = true;
                break;
            case VK_OEM_PLUS:
            case VK_ADD:
                session->gimbal.zoom = std::min(40.0, session->gimbal.zoom + 1.0);
                session->unsaved = true;
                break;
            case 'B':
                session->show_raw = !session->show_raw;
                break;
            case 'G':
                session->show_grid = !session->show_grid;
                break;
            case 'J': {
                double xy_step = session->workspace->defaults.live_nudge_xy_step;
                session->apply_nudge(xy_step, 0.0, 0.0, shift);
                break;
            }
            case 'L': {
                double xy_step = session->workspace->defaults.live_nudge_xy_step;
                session->apply_nudge(-xy_step, 0.0, 0.0, shift);
                break;
            }
            case 'I': {
                double xy_step = session->workspace->defaults.live_nudge_xy_step;
                session->apply_nudge(0.0, xy_step, 0.0, shift);
                break;
            }
            case 'K': {
                double xy_step = session->workspace->defaults.live_nudge_xy_step;
                session->apply_nudge(0.0, -xy_step, 0.0, shift);
                break;
            }
            case 'U': {
                double a_step = session->workspace->defaults.live_nudge_angle_step;
                session->apply_nudge(0.0, 0.0, a_step, shift);
                break;
            }
            case 'O': {
                double a_step = session->workspace->defaults.live_nudge_angle_step;
                session->apply_nudge(0.0, 0.0, -a_step, shift);
                break;
            }
            case '0':
                std::ranges::fill(session->nudge_x, 0.0);
                std::ranges::fill(session->nudge_y, 0.0);
                std::ranges::fill(session->nudge_angle, 0.0);
                session->dirty = true;
                session->unsaved = true;
                session->note = "RESET";
                break;
            case 'S':
                session->save();
                break;
        }
        return 0;
    }
    return DefWindowProcW(window_handle, message, wparam, lparam);
}

export Status run_live(const Workspace& workspace, const std::vector<std::string>& arguments) {
    if (arguments.size() < 5) {
        return fail("Usage: engine live <video> <start> <end> [--resolution 360p]");
    }

    auto source = workspace.resolve_media(arguments[2]);
    if (!source) return fail(std::move(source.error()));

    auto start_time = parse_number<double>(arguments[3], "live start");
    auto end_time = parse_number<double>(arguments[4], "live end");
    if (!start_time) return fail(std::move(start_time.error()));
    if (!end_time) return fail(std::move(end_time.error()));
    if (*end_time <= *start_time) return fail("End time must be greater than start time");

    const auto& d = workspace.defaults;
    const int fps = std::clamp(d.fps, 1, 240);
    const auto frame_step = std::chrono::microseconds(std::llround(1000000.0 / double(fps)));
    const std::uint64_t max_preview_bytes = std::uint64_t(std::max(64, d.live_max_ram_mb)) << 20;

    int preview_side = std::clamp(d.live_resolution, 120, 720);
    for (std::size_t i = 5; i < arguments.size(); ++i) {
        const std::string& arg = arguments[i];
        if (arg == "--resolution" || arg == "-r") {
            if (i + 1 >= arguments.size()) return fail("Missing value for " + arg);
            std::string value = to_lower(arguments[++i]);
            if (value.ends_with('p')) value.pop_back();
            auto parsed = parse_number<int>(value, "--resolution");
            if (!parsed) return fail(std::move(parsed.error()));
            preview_side = std::clamp(*parsed, 120, 720);
        } else if (!arg.empty() && arg[0] == '-') {
            return fail("Unknown option: " + arg);
        } else {
            return fail("Unexpected argument: " + arg);
        }
    }

    auto media = probe_media(*source);
    if (!media) return fail(std::move(media.error()));

    auto window = compute_motion_window(workspace, *source, *start_time, *end_time);
    if (!window) return fail(std::move(window.error()));

    auto raw_trf = ensure_raw_trf(workspace, *source, *window);
    if (!raw_trf) return fail(std::move(raw_trf.error()));

    LiveSession session;
    session.workspace = &workspace;
    session.media = *media;
    session.window = *window;
    session.trf_output = workspace.trf_gimbal_directory / ("w_" + window->key + ".trf");
    session.config_output = workspace.trf_gimbal_directory / ("w_" + window->key + ".cfg");
    session.nudge_output = workspace.trf_gimbal_directory / ("w_" + window->key + ".nudge");

    auto loaded_settings = load_gimbal_settings(session.config_output, default_gimbal_settings(d));
    if (!loaded_settings) return fail(std::move(loaded_settings.error()));
    session.gimbal = *loaded_settings;

    auto loaded_trf = load_trf(*raw_trf, media->width, media->height);
    if (!loaded_trf) return fail(std::move(loaded_trf.error()));
    session.trf = std::move(*loaded_trf);

    bool loaded_nudge = load_nudge(session.nudge_output, session.trf.x.size(),
                                   session.nudge_x, session.nudge_y, session.nudge_angle);

    double relative_start = std::max(0.0, *start_time - window->decode_start);
    session.frame_offset = std::max(0, int(std::lround(relative_start * double(fps))));
    double aspect = double(media->width) / std::max(1, media->height);

    auto apply_preview_size = [&](int side) {
        session.preview_width = media->vertical ? even_size(side) : even_size(int(std::lround(side * aspect)));
        session.preview_height = media->vertical ? even_size(int(std::lround(side / aspect))) : even_size(side);
    };
    apply_preview_size(preview_side);

    while (preview_side > 120 &&
           std::uint64_t(std::ceil((*end_time - *start_time) * double(fps))) *
           std::uint64_t(session.preview_width) * std::uint64_t(session.preview_height) * 3ULL > max_preview_bytes) {
        preview_side = std::max(120, preview_side - 60);
        apply_preview_size(preview_side);
    }

    // Decode from the exact window anchor used by vidstabdetect to prevent VFR frame drift.
    std::string filter = std::format(
        "fps={},trim=start={}:duration={},setpts=PTS-STARTPTS,scale={}:{}:flags={}",
        fps, format_number(relative_start), format_number(*end_time - *start_time),
        session.preview_width, session.preview_height, d.scale_flags_low);

    auto decoded_rgb = capture_bytes({
        "ffmpeg", "-v", "error", "-nostdin",
        "-ss", format_number(window->decode_start),
        "-t", format_number(window->decode_duration),
        "-i", to_utf8(*source),
        "-vf", filter,
        "-f", "rawvideo", "-pix_fmt", "rgb24", "pipe:1"
    });
    if (!decoded_rgb) return fail("Preview decode failed: " + decoded_rgb.error());

    session.rgb_frames = std::move(*decoded_rgb);
    std::size_t frame_bytes = std::size_t(session.preview_width) * std::size_t(session.preview_height) * 3;
    session.frame_count = session.rgb_frames.size() / frame_bytes;
    if (session.frame_count == 0) return fail("Preview decoded 0 frames");

    std::cout << std::format(
        "[Live] {} frames ({}x{}){} | Space/Arrows | Q/W radius | A/D shift | Z/C angle | E/R strength | -/+ zoom | B raw | G grid | IJKL/UO nudge (+Shift all) | 0 reset | S save\n",
        session.frame_count, session.preview_width, session.preview_height,
        loaded_nudge ? " [loaded nudges]" : "");

    TimerPeriodGuard timer_guard;
    HINSTANCE instance = GetModuleHandleW(nullptr);
    WNDCLASSW window_class{};
    window_class.style = CS_OWNDC;
    window_class.lpfnWndProc = live_window_proc;
    window_class.hInstance = instance;
    window_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    window_class.lpszClassName = L"EngineLiveWindow";
    RegisterClassW(&window_class);

    int window_width = media->vertical ? d.live_window_width_portrait : d.live_window_width_landscape;
    int window_height = int(std::lround(window_width / aspect));
    if (window_height > d.live_window_max_height) {
        window_height = d.live_window_max_height;
        window_width = int(std::lround(window_height * aspect));
    }
    RECT window_rect{0, 0, window_width, window_height};
    AdjustWindowRect(&window_rect, WS_OVERLAPPEDWINDOW, FALSE);

    HWND window_handle = CreateWindowExW(
        0, window_class.lpszClassName, L"Live",
        WS_OVERLAPPEDWINDOW | WS_VISIBLE,
        CW_USEDEFAULT, CW_USEDEFAULT,
        window_rect.right - window_rect.left,
        window_rect.bottom - window_rect.top,
        nullptr, nullptr, instance, &session);
    if (!window_handle) {
        return fail("CreateWindowExW failed");
    }

    HDC device_context = GetDC(window_handle);
    PIXELFORMATDESCRIPTOR descriptor{};
    descriptor.nSize = sizeof(descriptor);
    descriptor.nVersion = 1;
    descriptor.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    descriptor.iPixelType = PFD_TYPE_RGBA;
    descriptor.cColorBits = 24;

    int pixel_format = ChoosePixelFormat(device_context, &descriptor);
    if (!pixel_format || !SetPixelFormat(device_context, pixel_format, &descriptor)) {
        ReleaseDC(window_handle, device_context);
        DestroyWindow(window_handle);
        return fail("Failed to initialize OpenGL pixel format");
    }

    HGLRC gl_context = wglCreateContext(device_context);
    if (!gl_context || !wglMakeCurrent(device_context, gl_context)) {
        if (gl_context) wglDeleteContext(gl_context);
        ReleaseDC(window_handle, device_context);
        DestroyWindow(window_handle);
        return fail("Failed to activate OpenGL context");
    }

    int texture_width = next_power_of_two(session.preview_width);
    int texture_height = next_power_of_two(session.preview_height);
    std::vector<std::uint8_t> black_backing(std::size_t(texture_width) * std::size_t(texture_height) * 3, 0);

    GLuint texture_id = 0;
    glGenTextures(1, &texture_id);
    glBindTexture(GL_TEXTURE_2D, texture_id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, texture_width, texture_height, 0, GL_RGB, GL_UNSIGNED_BYTE, black_backing.data());
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, session.preview_width, session.preview_height,
                    GL_RGB, GL_UNSIGNED_BYTE, session.rgb_frames.data());

    float u0 = 0.5f / float(texture_width);
    float v0 = 0.5f / float(texture_height);
    float u1 = (float(session.preview_width) - 0.5f) / float(texture_width);
    float v1 = (float(session.preview_height) - 0.5f) / float(texture_height);

    std::size_t uploaded_frame = 0;
    std::string last_title;
    auto next_tick = std::chrono::steady_clock::now();
    bool running = true;

    while (running) {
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
                auto remaining_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                    next_tick + frame_step - now).count();
                DWORD wait_ms = DWORD(std::clamp<long long>(remaining_ms, 1, 16));
                MsgWaitForMultipleObjects(0, nullptr, FALSE, wait_ms, QS_ALLINPUT);
            }
            continue;
        }
        session.needs_redraw = false;

        if (uploaded_frame != session.current_frame) {
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, session.preview_width, session.preview_height,
                            GL_RGB, GL_UNSIGNED_BYTE,
                            session.rgb_frames.data() + session.current_frame * frame_bytes);
            uploaded_frame = session.current_frame;
        }

        RECT client{};
        GetClientRect(window_handle, &client);
        int client_width = std::max(1, int(client.right));
        int client_height = std::max(1, int(client.bottom));

        glDisable(GL_SCISSOR_TEST);
        glViewport(0, 0, client_width, client_height);
        glClearColor(0.08f, 0.09f, 0.11f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);

        int view_width = client_width;
        int view_height = int(std::lround(client_width / aspect));
        if (view_height > client_height) {
            view_height = client_height;
            view_width = int(std::lround(client_height * aspect));
        }
        int view_x = (client_width - view_width) / 2;
        int view_y = (client_height - view_height) / 2;

        // Clear the active frame rectangle to black so uncovered borders match vidstabtransform crop=black.
        glEnable(GL_SCISSOR_TEST);
        glScissor(view_x, view_y, view_width, view_height);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        glViewport(view_x, view_y, view_width, view_height);

        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrtho(-aspect, aspect, -1.0, 1.0, -1.0, 1.0);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();

        if (!session.show_raw && session.trf.valid && !session.trajectory.shift_x.empty()) {
            std::size_t index = std::min(session.trajectory.shift_x.size() - 1,
                                         std::size_t(session.frame_offset) + session.current_frame);
            double scale = 1.0 + session.gimbal.zoom / 100.0;
            glScaled(scale, scale, 1.0);
            glTranslated(-(session.trajectory.shift_x[index] / std::max(1, media->width)) * 2.0 * aspect,
                         +(session.trajectory.shift_y[index] / std::max(1, media->height)) * 2.0,
                         0.0);
            glRotated(session.trajectory.shift_angle[index] * RadiansToDegrees, 0.0, 0.0, 1.0);
        }

        glEnable(GL_TEXTURE_2D);
        glColor3f(1.0f, 1.0f, 1.0f);
        glBegin(GL_QUADS);
        glTexCoord2f(u0, v1); glVertex2d(-aspect, -1.0);
        glTexCoord2f(u1, v1); glVertex2d(aspect, -1.0);
        glTexCoord2f(u1, v0); glVertex2d(aspect, 1.0);
        glTexCoord2f(u0, v0); glVertex2d(-aspect, 1.0);
        glEnd();
        glDisable(GL_TEXTURE_2D);

        if (session.show_grid) {
            glLoadIdentity();
            glColor3f(0.25f, 0.85f, 0.55f);
            glBegin(GL_LINES);
            for (int i = -1; i <= 1; ++i) {
                glVertex2d(aspect * i / 3.0, -1.0); glVertex2d(aspect * i / 3.0, 1.0);
                glVertex2d(-aspect, i / 3.0);       glVertex2d(aspect, i / 3.0);
            }
            glEnd();
        }
        glDisable(GL_SCISSOR_TEST);
        SwapBuffers(device_context);

        std::string title = std::format(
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
            session.note.empty() ? "" : (" | " + session.note));
        if (title != last_title) {
            SetWindowTextW(window_handle, to_wide(title).c_str());
            last_title = std::move(title);
        }
    }

    glDeleteTextures(1, &texture_id);
    wglMakeCurrent(nullptr, nullptr);
    wglDeleteContext(gl_context);
    ReleaseDC(window_handle, device_context);
    DestroyWindow(window_handle);
    return {};
}