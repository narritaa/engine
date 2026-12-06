#if defined(__EMSCRIPTEN__)
    #include <emscripten/emscripten.h>
    #define API_EXPORT EMSCRIPTEN_KEEPALIVE
#else
    #define API_EXPORT
#endif

struct mixer_session {
    audio_mixer mixer;
    std::vector<float> scratch;
    mixer_session(const ducking& settings, std::span<const mute_region> mutes)
        : mixer(settings, mutes) {}
};

static std::string api_last_error;
static std::string api_last_result;
static std::uint32_t api_next_handle = 1;
static std::unordered_map<std::uint32_t, std::unique_ptr<motion_tracker>> tracker_slots;
static std::unordered_map<std::uint32_t, std::unique_ptr<trf_data>> trf_slots;
static std::unordered_map<std::uint32_t, std::unique_ptr<mixer_session>> mixer_slots;

template <typename T>
static std::uint32_t insert_handle(std::unordered_map<std::uint32_t, std::unique_ptr<T>>& table,
                                   std::unique_ptr<T> value) {
    std::uint32_t id = api_next_handle++;
    if (id == 0) id = api_next_handle++;
    table.emplace(id, std::move(value));
    return id;
}

static void append_json_string(std::string& out, std::string_view text) {
    out.push_back('"');
    out += escape_json(text);
    out.push_back('"');
}

static std::string serialize_script_json(const script_document& doc, std::span<const std::string> warnings) {
    std::string out;
    out.reserve(4096);

    out += "{\"aspect\":"; append_json_string(out, doc.aspect);
    out += ",\"vertical_layout\":"; append_json_string(out, doc.vertical_layout);
    std::format_to(std::back_inserter(out),
                   ",\"audio\":{{\"duck_depth\":{},\"duck_threshold\":{}}}",
                   format_number(doc.audio.duck_depth, 3), format_number(doc.audio.duck_threshold, 3));

    out += ",\"speakers\":{";
    bool first = true;
    for (const auto& [name, color] : doc.speakers) {
        if (!first) out.push_back(',');
        first = false;
        append_json_string(out, name);
        out.push_back(':');
        append_json_string(out, color);
    }

    out += "},\"clips\":[";
    for (std::size_t i = 0; i < doc.clips.size(); ++i) {
        const auto& c = doc.clips[i];
        if (i > 0) out.push_back(',');
        std::string_view kind = (c.kind == clip_kind::card) ? "card" : (c.kind == clip_kind::photo ? "photo" : "video");
        out += "{\"kind\":"; append_json_string(out, kind);
        out += ",\"id\":"; append_json_string(out, c.id);
        out += ",\"source\":"; append_json_string(out, c.source);
        out += ",\"layout\":"; append_json_string(out, c.layout);
        out += ",\"stabilization\":"; append_json_string(out, c.stabilization);
        out += ",\"clock_text\":"; append_json_string(out, c.clock_text);
        out += ",\"background_color\":"; append_json_string(out, c.background_color);
        out += ",\"title\":"; append_json_string(out, c.title);
        out += ",\"subtitle\":"; append_json_string(out, c.subtitle);
        out += ",\"filter\":"; append_json_string(out, c.filter);
        std::format_to(std::back_inserter(out),
                       ",\"start\":{},\"end\":{},\"duration\":{},\"speed\":{},\"fade_in\":{},\"fade_out\":{},\"gain_db\":",
                       format_number(c.start, 4), format_number(c.end, 4), format_number(c.duration, 4),
                       format_number(c.speed, 4), format_number(c.fade_in, 3), format_number(c.fade_out, 3));
        if (c.gain_db) out += format_number(*c.gain_db, 2);
        else out += "null";
        std::format_to(std::back_inserter(out),
                       ",\"show_clock\":{},\"mute_audio\":{},\"mute_music\":{},\"polish_audio\":{},\"custom_gimbal\":{},"
                       "\"gimbal\":{{\"radius\":{},\"max_shift\":{},\"max_angle\":{},\"strength\":{},\"zoom\":{}}},\"censors\":[",
                       c.show_clock ? "true" : "false", c.mute_audio ? "true" : "false",
                       c.mute_music ? "true" : "false", c.polish_audio ? "true" : "false",
                       c.custom_gimbal ? "true" : "false",
                       c.gimbal.radius, format_number(c.gimbal.max_shift, 2), format_number(c.gimbal.max_angle, 4),
                       format_number(c.gimbal.strength, 3), format_number(c.gimbal.zoom, 2));
        for (std::size_t k = 0; k < c.censors.size(); ++k) {
            if (k > 0) out.push_back(',');
            std::format_to(std::back_inserter(out), "{{\"start\":{},\"duration\":{}}}",
                           format_number(c.censors[k].start, 3), format_number(c.censors[k].duration, 3));
        }
        out += "]}";
    }

    out += "],\"subtitles\":[";
    for (std::size_t i = 0; i < doc.subtitles.size(); ++i) {
        const auto& s = doc.subtitles[i];
        if (i > 0) out.push_back(',');
        out += "{\"clip_id\":"; append_json_string(out, s.clip_id);
        out += ",\"speaker\":"; append_json_string(out, s.speaker);
        out += ",\"primary\":"; append_json_string(out, s.primary_text);
        out += ",\"secondary\":"; append_json_string(out, s.secondary_text);
        out += ",\"color\":"; append_json_string(out, s.color);
        std::format_to(std::back_inserter(out),
                       ",\"start\":{},\"end\":{},\"y_percent\":{},\"font_size\":{},\"slot\":{},\"bold\":{},\"italic\":{}}}",
                       format_number(s.start, 3), format_number(s.end, 3), format_number(s.y_percent, 2),
                       s.font_size, s.slot, s.bold ? "true" : "false", s.italic ? "true" : "false");
    }

    out += "],\"notes\":[";
    for (std::size_t i = 0; i < doc.notes.size(); ++i) {
        const auto& n = doc.notes[i];
        if (i > 0) out.push_back(',');
        out += "{\"clip_id\":"; append_json_string(out, n.clip_id);
        out += ",\"primary\":"; append_json_string(out, n.primary_text);
        out += ",\"secondary\":"; append_json_string(out, n.secondary_text);
        out += ",\"color\":"; append_json_string(out, n.color);
        std::format_to(std::back_inserter(out),
                       ",\"start\":{},\"end\":{},\"x_percent\":{},\"y_percent\":{},\"rotation\":{},\"font_size\":{},\"boxed\":{},\"bold\":{},\"italic\":{}}}",
                       format_number(n.start, 3), format_number(n.end, 3),
                       format_number(n.x_percent, 2), format_number(n.y_percent, 2),
                       format_number(n.rotation, 2), n.font_size,
                       n.boxed ? "true" : "false", n.bold ? "true" : "false", n.italic ? "true" : "false");
    }

    out += "],\"music\":[";
    for (std::size_t i = 0; i < doc.music.size(); ++i) {
        const auto& m = doc.music[i];
        if (i > 0) out.push_back(',');
        out += "{\"path\":"; append_json_string(out, m.path);
        out += ",\"from_clip_id\":"; append_json_string(out, m.from_clip_id);
        out += ",\"to_clip_id\":"; append_json_string(out, m.to_clip_id);
        std::format_to(std::back_inserter(out), ",\"source_start\":{},\"volume_db\":{},\"fade_in\":{},\"fade_out\":{}}}",
                       format_number(m.source_start, 3), format_number(m.volume_db, 2),
                       format_number(m.fade_in, 3), format_number(m.fade_out, 3));
    }

    out += "],\"sfx\":[";
    for (std::size_t i = 0; i < doc.sfx.size(); ++i) {
        const auto& f = doc.sfx[i];
        if (i > 0) out.push_back(',');
        out += "{\"clip_id\":"; append_json_string(out, f.clip_id);
        out += ",\"path\":"; append_json_string(out, f.path);
        std::format_to(std::back_inserter(out), ",\"start\":{},\"source_start\":{},\"duration\":{},\"gain_db\":{},\"fade_in\":{},\"fade_out\":{}}}",
                       format_number(f.start, 3), format_number(f.source_start, 3), format_number(f.duration, 3),
                       format_number(f.gain_db, 2), format_number(f.fade_in, 3), format_number(f.fade_out, 3));
    }

    out += "],\"voiceovers\":[";
    for (std::size_t i = 0; i < doc.voiceovers.size(); ++i) {
        const auto& v = doc.voiceovers[i];
        if (i > 0) out.push_back(',');
        out += "{\"clip_id\":"; append_json_string(out, v.clip_id);
        out += ",\"path\":"; append_json_string(out, v.path);
        std::format_to(std::back_inserter(out), ",\"start\":{},\"source_start\":{},\"duration\":{},\"gain_db\":{},\"fade_in\":{},\"fade_out\":{},\"polish\":{}}}",
                       format_number(v.start, 3), format_number(v.source_start, 3), format_number(v.duration, 3),
                       format_number(v.gain_db, 2), format_number(v.fade_in, 3), format_number(v.fade_out, 3),
                       v.polish ? "true" : "false");
    }

    out += "],\"warnings\":[";
    for (std::size_t i = 0; i < warnings.size(); ++i) {
        if (i > 0) out.push_back(',');
        append_json_string(out, warnings[i]);
    }
    out += "]}";
    return out;
}

extern "C" {

API_EXPORT void* mem_alloc(std::size_t bytes) { return std::malloc(bytes ? bytes : 1); }
API_EXPORT void mem_free(void* ptr) { std::free(ptr); }
API_EXPORT const char* last_error() { return api_last_error.c_str(); }
API_EXPORT const char* result_ptr() { return api_last_result.data(); }
API_EXPORT std::size_t result_size() { return api_last_result.size(); }

API_EXPORT int script_parse_json(const char* script_ptr, std::size_t script_len,
                                 const char* defaults_ptr, std::size_t defaults_len) {
    api_last_error.clear();
    engine_defaults defs;
    if (defaults_ptr && defaults_len > 0) {
        auto parsed_defs = parse_engine_defaults(std::string_view(defaults_ptr, defaults_len), defs);
        if (!parsed_defs) { api_last_error = std::move(parsed_defs.error()); return 0; }
        defs = std::move(*parsed_defs);
    }

    std::vector<std::string> warnings;
    set_diag_sink([&](const diag_message& msg) {
        if (msg.level == diag_level::warn) warnings.push_back(msg.text);
    });
    auto doc = parse_script(std::string_view(script_ptr ? script_ptr : "", script_len), "project.txt", {}, defs);
    set_diag_sink({});

    if (!doc) { api_last_error = std::move(doc.error()); return 0; }
    api_last_result = serialize_script_json(*doc, warnings);
    return 1;
}

API_EXPORT int subtitles_build(const char* script_ptr, std::size_t script_len,
                               const char* defaults_ptr, std::size_t defaults_len,
                               const double* clip_durations, std::size_t clip_count,
                               int play_width, int play_height, int include_srt) {
    api_last_error.clear();
    engine_defaults defs;
    if (defaults_ptr && defaults_len > 0) {
        auto parsed_defs = parse_engine_defaults(std::string_view(defaults_ptr, defaults_len), defs);
        if (!parsed_defs) { api_last_error = std::move(parsed_defs.error()); return 0; }
        defs = std::move(*parsed_defs);
    }

    auto doc = parse_script(std::string_view(script_ptr ? script_ptr : "", script_len), "project.txt", {}, defs);
    if (!doc) { api_last_error = std::move(doc.error()); return 0; }

    std::vector<timeline_clip> timeline;
    timeline.reserve(doc->clips.size());
    double cursor = 0.0;
    for (std::size_t i = 0; i < doc->clips.size(); ++i) {
        const auto& c = doc->clips[i];
        double dur = (clip_durations && i < clip_count && clip_durations[i] > 0.0)
            ? clip_durations[i]
            : (c.kind == clip_kind::video
                ? std::max(0.05, (c.end - c.start) / std::max(0.25, c.speed))
                : std::max(0.5, c.duration));
        timeline.push_back({i, cursor, cursor + dur, dur, std::nullopt});
        cursor += dur;
    }

    auto built = build_subtitles(timeline, *doc, {}, defs,
                                 std::max(16, play_width), std::max(16, play_height),
                                 include_srt != 0);
    std::string out;
    out.reserve(built.ass.size() + built.srt.size() + 64);
    std::format_to(std::back_inserter(out), "{{\"event_count\":{},\"ass\":", built.event_count);
    append_json_string(out, built.ass);
    out += ",\"srt\":";
    append_json_string(out, built.srt);
    out.push_back('}');
    api_last_result = std::move(out);
    return 1;
}

// --- Motion tracker & gimbal trajectory handles ---

API_EXPORT std::uint32_t tracker_create(int width, int height, int search_radius) {
    return insert_handle(tracker_slots, std::make_unique<motion_tracker>(width, height, search_radius));
}

API_EXPORT void tracker_push_luma(std::uint32_t handle, const std::uint8_t* ptr, std::size_t len) {
    if (!ptr) return;
    if (auto it = tracker_slots.find(handle); it != tracker_slots.end()) {
        it->second->push_luma(std::span<const std::uint8_t>(ptr, len));
    }
}

API_EXPORT void tracker_push_rgba(std::uint32_t handle, const std::uint8_t* ptr, std::size_t len) {
    if (!ptr) return;
    if (auto it = tracker_slots.find(handle); it != tracker_slots.end()) {
        it->second->push_rgba(std::span<const std::uint8_t>(ptr, len));
    }
}

API_EXPORT std::uint32_t tracker_finish(std::uint32_t handle) {
    auto it = tracker_slots.find(handle);
    if (it == tracker_slots.end()) return 0;
    return insert_handle(trf_slots, std::make_unique<trf_data>(it->second->finish()));
}

API_EXPORT void tracker_destroy(std::uint32_t handle) { tracker_slots.erase(handle); }

API_EXPORT std::uint32_t trf_parse(const std::uint8_t* ptr, std::size_t len, int width, int height) {
    api_last_error.clear();
    if (!ptr || len == 0) { api_last_error = "Empty TRF buffer"; return 0; }
    auto parsed = parse_trf(std::span<const std::uint8_t>(ptr, len), width, height);
    if (!parsed) { api_last_error = std::move(parsed.error()); return 0; }
    return insert_handle(trf_slots, std::make_unique<trf_data>(std::move(*parsed)));
}

API_EXPORT std::size_t trf_frame_count(std::uint32_t handle) {
    auto it = trf_slots.find(handle);
    return it == trf_slots.end() ? 0 : it->second->x.size();
}

API_EXPORT int trf_frame_width(std::uint32_t handle) {
    auto it = trf_slots.find(handle);
    return it == trf_slots.end() ? 0 : it->second->frame_width;
}

API_EXPORT int trf_frame_height(std::uint32_t handle) {
    auto it = trf_slots.find(handle);
    return it == trf_slots.end() ? 0 : it->second->frame_height;
}

// Writes interleaved [shift_x, shift_y, shift_angle_rad] floats per frame into out_xya (size >= frames * 3).
// When normalized != 0, shift_x and shift_y are divided by frame_width / frame_height for direct Canvas/CSS transforms.
API_EXPORT std::size_t trf_solve(std::uint32_t handle,
                                 int radius, double max_shift, double max_angle, double strength,
                                 const double* nudge_x, const double* nudge_y, const double* nudge_angle,
                                 int normalized, float* out_xya) {
    if (!out_xya) return 0;
    auto it = trf_slots.find(handle);
    if (it == trf_slots.end()) return 0;

    const trf_data& data = *it->second;
    std::size_t n = data.x.size();
    auto traj = solve_trajectory(
        data,
        gimbal_settings{radius, max_shift, max_angle, strength, 0.0},
        nudge_x ? std::span<const double>(nudge_x, n) : std::span<const double>{},
        nudge_y ? std::span<const double>(nudge_y, n) : std::span<const double>{},
        nudge_angle ? std::span<const double>(nudge_angle, n) : std::span<const double>{});

    double scale_x = (normalized && data.frame_width > 0) ? (1.0 / double(data.frame_width)) : 1.0;
    double scale_y = (normalized && data.frame_height > 0) ? (1.0 / double(data.frame_height)) : 1.0;

    for (std::size_t i = 0; i < n; ++i) {
        out_xya[i * 3 + 0] = static_cast<float>(traj.shift_x[i] * scale_x);
        out_xya[i * 3 + 1] = static_cast<float>(traj.shift_y[i] * scale_y);
        out_xya[i * 3 + 2] = static_cast<float>(traj.shift_angle[i]);
    }
    return n;
}

API_EXPORT void trf_destroy(std::uint32_t handle) { trf_slots.erase(handle); }

// --- Streaming Audio DSP Mixer handles (48kHz stereo interleaved float32 for WebCodecs AudioEncoder) ---

API_EXPORT std::uint32_t mixer_create(double depth, double threshold, double attack, double release,
                                      double ceiling, double rms_window, double lookahead,
                                      const double* mute_triplets, std::size_t mute_count) {
    std::vector<mute_region> mutes;
    if (mute_triplets && mute_count > 0) {
        mutes.reserve(mute_count);
        for (std::size_t i = 0; i < mute_count; ++i) {
            mutes.push_back({mute_triplets[i * 3], mute_triplets[i * 3 + 1], mute_triplets[i * 3 + 2]});
        }
    }
    ducking settings{depth, threshold, ceiling, attack, release, rms_window, lookahead};
    return insert_handle(mixer_slots, std::make_unique<mixer_session>(settings, mutes));
}

API_EXPORT std::size_t mixer_lookahead_frames(std::uint32_t handle) {
    auto it = mixer_slots.find(handle);
    return it == mixer_slots.end() ? 0 : it->second->mixer.lookahead_frames();
}

API_EXPORT std::size_t mixer_process_f32(std::uint32_t handle,
                                         const float* dialogue, const float* music, const float* effects,
                                         std::size_t frame_count, float* out_f32) {
    if (!out_f32 || frame_count == 0) return 0;
    auto it = mixer_slots.find(handle);
    if (it == mixer_slots.end()) return 0;

    std::size_t samples = frame_count * 2;
    auto& session = *it->second;
    session.mixer.process_block_f32(
        dialogue ? std::span<const float>(dialogue, samples) : std::span<const float>{},
        music ? std::span<const float>(music, samples) : std::span<const float>{},
        effects ? std::span<const float>(effects, samples) : std::span<const float>{},
        frame_count, session.scratch);
    if (!session.scratch.empty()) {
        std::memcpy(out_f32, session.scratch.data(), session.scratch.size() * sizeof(float));
    }
    return session.scratch.size() / 2;
}

API_EXPORT std::size_t mixer_flush_f32(std::uint32_t handle, float* out_f32) {
    if (!out_f32) return 0;
    auto it = mixer_slots.find(handle);
    if (it == mixer_slots.end()) return 0;

    auto& session = *it->second;
    session.mixer.flush_f32(session.scratch);
    if (!session.scratch.empty()) {
        std::memcpy(out_f32, session.scratch.data(), session.scratch.size() * sizeof(float));
    }
    return session.scratch.size() / 2;
}

API_EXPORT void mixer_destroy(std::uint32_t handle) { mixer_slots.erase(handle); }

} // extern "C"
