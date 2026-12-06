export module core.script;

import std;
import core.text;
import core.defaults;

export enum class clip_kind { video, photo, card };

export struct censor_span {
    double start = 0.0;
    double duration = 0.0;
};

export struct audio_settings {
    double duck_depth = -11.5;
    double duck_threshold = -34.0;
};

export struct clip {
    clip_kind kind = clip_kind::video;
    std::string id;
    std::string source;
    std::string layout = "inherit";
    std::string stabilization = "gimbal";
    std::string clock_text;
    std::string background_color = "#181B19";
    std::string title;
    std::string subtitle;
    std::string filter;
    double start = 0.0;
    double end = 0.0;
    double duration = 3.0;
    double speed = 1.0;
    double fade_in = 0.0;
    double fade_out = 0.0;
    std::optional<double> gain_db;
    bool show_clock = false;
    bool mute_audio = false;
    bool mute_music = false;
    bool polish_audio = true;
    bool custom_gimbal = false;
    gimbal_settings gimbal;
    std::vector<censor_span> censors;
};

export struct subtitle_entry {
    std::string clip_id;
    std::string speaker = "GROUP";
    std::string primary_text;
    std::string secondary_text;
    std::string color;
    double start = 0.0;
    double end = 0.0;
    double y_percent = -1.0;
    int font_size = 0;
    int slot = -1;
    bool bold = true;
    bool italic = false;
};

export struct note_entry {
    std::string clip_id;
    std::string primary_text;
    std::string secondary_text;
    std::string color = "#F2ECD9";
    double start = 0.0;
    double end = 0.0;
    double x_percent = 50.0;
    double y_percent = 50.0;
    double rotation = 0.0;
    int font_size = 36;
    bool boxed = true;
    bool bold = false;
    bool italic = false;
};

export struct music_entry {
    std::string path;
    std::string from_clip_id;
    std::string to_clip_id;
    double source_start = 0.0;
    double volume_db = -7.0;
    double fade_in = 0.6;
    double fade_out = 1.2;
};

export struct sfx_entry {
    std::string clip_id;
    std::string path;
    double start = 0.0;
    double source_start = 0.0;
    double duration = 0.0;
    double gain_db = 0.0;
    double fade_in = 0.0;
    double fade_out = 0.0;
};

export struct voiceover_entry {
    std::string clip_id;
    std::string path;
    double start = 0.0;
    double source_start = 0.0;
    double duration = 0.0;
    double gain_db = 0.0;
    double fade_in = 0.025;
    double fade_out = 0.03;
    bool polish = true;
};

export struct script_document {
    std::string aspect = "16:9";
    std::string vertical_layout = "journal";
    audio_settings audio;
    key_value_map speakers;
    std::vector<clip> clips;
    std::vector<subtitle_entry> subtitles;
    std::vector<note_entry> notes;
    std::vector<music_entry> music;
    std::vector<sfx_entry> sfx;
    std::vector<voiceover_entry> voiceovers;
};

template <typename Number>
static status read_number_option(const key_value_map& options,
                                 std::string_view key,
                                 std::string_view location,
                                 Number& target) {
    auto it = options.find(std::string(key));
    if (it == options.end()) return {};
    auto parsed = parse_number<Number>(it->second, std::format("{} {}", location, key));
    if (!parsed) return fail(std::move(parsed.error()));
    target = *parsed;
    return {};
}

template <typename Number>
static status read_number_option_flag(const key_value_map& options,
                                      std::string_view key,
                                      std::string_view location,
                                      Number& target,
                                      bool& was_set) {
    auto it = options.find(std::string(key));
    if (it == options.end()) return {};
    auto parsed = parse_number<Number>(it->second, std::format("{} {}", location, key));
    if (!parsed) return fail(std::move(parsed.error()));
    target = *parsed;
    was_set = true;
    return {};
}

static status read_bool_option(const key_value_map& options,
                               std::string_view key,
                               std::string_view location,
                               bool& target) {
    auto it = options.find(std::string(key));
    if (it == options.end()) return {};
    auto parsed = parse_bool(it->second, std::format("{} {}", location, key));
    if (!parsed) return fail(std::move(parsed.error()));
    target = *parsed;
    return {};
}

static result<std::string> parse_hex_color(std::string_view raw, std::string_view context) {
    std::string text = trim(raw);
    if (!text.empty() && text.front() == '#') text.erase(0, 1);
    if (text.size() != 6 || !std::ranges::all_of(text, [](unsigned char ch) { return std::isxdigit(ch) != 0; })) {
        return fail("Invalid color '{}' ({}; expected #RRGGBB)", raw, context);
    }
    return "#" + to_upper(std::move(text));
}

static status parse_layout_name(std::string_view raw, std::string_view location, bool allow_inherit, std::string& target) {
    std::string v = to_lower(std::string(raw));
    if (v != "journal" && v != "blur" && v != "full" && (!allow_inherit || v != "inherit")) {
        return fail("{}: invalid layout '{}' (expected {}journal, blur, or full)", location, raw, allow_inherit ? "inherit, " : "");
    }
    target = std::move(v);
    return {};
}

static status apply_fade_options(const key_value_map& options, std::string_view location, double& fade_in, double& fade_out) {
    if (auto st = read_number_option(options, "fade_in", location, fade_in); !st) return st;
    if (auto st = read_number_option(options, "fade_out", location, fade_out); !st) return st;
    fade_in = std::max(0.0, fade_in);
    fade_out = std::max(0.0, fade_out);
    return {};
}

static status apply_audio_options(const key_value_map& options,
                                  std::string_view location,
                                  double& source_start,
                                  double& duration,
                                  double& gain_db,
                                  double& fade_in,
                                  double& fade_out) {
    if (auto st = read_number_option(options, "source_start", location, source_start); !st) return st;
    if (auto st = read_number_option(options, "duration", location, duration); !st) return st;
    if (auto st = read_number_option(options, "gain", location, gain_db); !st) return st;
    source_start = std::max(0.0, source_start);
    duration = std::max(0.0, duration);
    return apply_fade_options(options, location, fade_in, fade_out);
}

static void split_secondary_and_options(const std::vector<std::string>& fields,
                                        std::size_t index,
                                        std::initializer_list<std::string_view> allowed,
                                        std::string& secondary,
                                        std::string& option_text) {
    if (fields.size() <= index) return;
    if (fields.size() == index + 1 && is_key_values(fields[index], allowed)) {
        option_text = fields[index];
    } else {
        secondary = fields[index];
        if (fields.size() > index + 1) option_text = fields[index + 1];
    }
}

export result<script_document> parse_script(std::string_view content,
                                            std::string_view source_name,
                                            const key_value_map& default_speakers,
                                            const engine_defaults& defaults = {}) {
    script_document doc;
    doc.audio.duck_depth = defaults.audio.duck.depth;
    doc.audio.duck_threshold = defaults.audio.duck.threshold;
    doc.speakers = default_speakers;
    if (!doc.speakers.contains("GROUP")) doc.speakers["GROUP"] = "#FFFFFF";

    struct pending_censor { std::string clip_id; censor_span span; std::string location; };
    struct pending_ref    { std::string location; std::string kind; std::string clip_id; };

    std::unordered_map<std::string, std::size_t> clip_index;
    std::vector<pending_censor> pending_censors;
    std::vector<pending_ref> pending_refs;

    auto register_clip = [&](clip c, std::string_view loc) -> status {
        if (c.id.empty()) return fail("{}: empty clip id", loc);
        if (c.id == "." || c.id == ".." ||
            c.id.find_first_of("<>:\"/\\|?*") != std::string::npos ||
            std::ranges::any_of(c.id, [](unsigned char ch) { return ch < 32; })) {
            return fail("{}: invalid clip id '{}' (unsafe filename characters)", loc, c.id);
        }
        if (clip_index.contains(c.id)) return fail("{}: duplicate clip id '{}'", loc, c.id);
        clip_index[c.id] = doc.clips.size();
        doc.clips.push_back(std::move(c));
        return {};
    };

    std::string error_msg;
    auto abort_with = [&](std::string msg) -> bool { error_msg = std::move(msg); return false; };

    for_each_line(content, [&](int line_no, std::string_view raw_line) -> bool {
        std::string line = trim(raw_line);
        if (line.empty() || line[0] == '#') return true;

        std::string loc = std::format("{}:{}", source_name, line_no);
        auto sep = line.find_first_of(" \t");
        if (sep == std::string::npos) return abort_with(std::format("{}: malformed line '{}'", loc, line));

        std::string keyword = to_lower(line.substr(0, sep));
        std::string remainder = trim(std::string_view(line).substr(sep + 1));
        auto fields = split(remainder, '|');

        if (keyword == "target") {
            if (!fields.empty() && !fields[0].empty()) {
                if (fields[0] != "16:9" && fields[0] != "9:16") {
                    return abort_with(std::format("{}: invalid target aspect '{}' (expected 16:9 or 9:16)", loc, fields[0]));
                }
                doc.aspect = fields[0];
            }
            if (fields.size() >= 2 && !fields[1].empty()) {
                if (auto st = parse_layout_name(fields[1], loc, false, doc.vertical_layout); !st) return abort_with(std::move(st.error()));
            }
        } else if (keyword == "speaker" && fields.size() >= 2) {
            auto color = parse_hex_color(fields[1], loc + " speaker color");
            if (!color) return abort_with(std::move(color.error()));
            doc.speakers[to_upper(fields[0])] = std::move(*color);
        } else if (keyword == "audio") {
            auto opts = parse_key_values_strict(remainder, loc, {"duck", "threshold"});
            if (!opts) return abort_with(std::move(opts.error()));
            if (auto st = read_number_option(*opts, "duck", loc, doc.audio.duck_depth); !st) return abort_with(std::move(st.error()));
            if (auto st = read_number_option(*opts, "threshold", loc, doc.audio.duck_threshold); !st) return abort_with(std::move(st.error()));
        } else if (keyword == "card" && fields.size() >= 4) {
            auto duration = parse_number<double>(fields[1], loc + " card duration");
            if (!duration) return abort_with(std::move(duration.error()));
            if (*duration <= 0.0) return abort_with(std::format("{}: card duration must be greater than 0", loc));
            auto bg = parse_hex_color(
                fields[2].empty() ? std::string_view(defaults.layout.style.card_background) : std::string_view(fields[2]),
                loc + " card color");
            if (!bg) return abort_with(std::move(bg.error()));

            clip c;
            c.kind = clip_kind::card;
            c.id = fields[0];
            c.duration = *duration;
            c.background_color = std::move(*bg);
            c.title = fields[3];

            std::string opt_text;
            const std::initializer_list<std::string_view> keys = {"fade_in", "fade_out"};
            split_secondary_and_options(fields, 4, keys, c.subtitle, opt_text);
            auto opts = parse_key_values_strict(opt_text, loc, keys);
            if (!opts) return abort_with(std::move(opts.error()));
            if (auto st = apply_fade_options(*opts, loc, c.fade_in, c.fade_out); !st) return abort_with(std::move(st.error()));
            if (auto st = register_clip(std::move(c), loc); !st) return abort_with(std::move(st.error()));
        } else if (keyword == "photo" && fields.size() >= 3) {
            auto duration = parse_number<double>(fields[2], loc + " photo duration");
            if (!duration) return abort_with(std::move(duration.error()));
            if (*duration <= 0.0) return abort_with(std::format("{}: photo duration must be greater than 0", loc));

            clip c;
            c.kind = clip_kind::photo;
            c.id = fields[0];
            c.source = fields[1];
            c.duration = *duration;
            if (fields.size() >= 4) {
                auto opts = parse_key_values_strict(fields[3], loc, {"layout", "filter", "fade_in", "fade_out"});
                if (!opts) return abort_with(std::move(opts.error()));
                if (auto it = opts->find("layout"); it != opts->end()) {
                    if (auto st = parse_layout_name(it->second, loc, true, c.layout); !st) return abort_with(std::move(st.error()));
                }
                if (auto it = opts->find("filter"); it != opts->end()) c.filter = it->second;
                if (auto st = apply_fade_options(*opts, loc, c.fade_in, c.fade_out); !st) return abort_with(std::move(st.error()));
            }
            if (auto st = register_clip(std::move(c), loc); !st) return abort_with(std::move(st.error()));
        } else if (keyword == "clip" && fields.size() >= 4) {
            auto start = parse_number<double>(fields[2], loc + " clip start");
            auto end = parse_number<double>(fields[3], loc + " clip end");
            if (!start) return abort_with(std::move(start.error()));
            if (!end) return abort_with(std::move(end.error()));
            if (*start < 0.0) return abort_with(std::format("{}: clip start cannot be negative", loc));
            if (*end <= *start) return abort_with(std::format("{}: clip end must be greater than start", loc));

            clip c;
            c.id = fields[0];
            c.source = fields[1];
            c.start = *start;
            c.end = *end;
            c.gimbal = defaults.gimbal;

            if (fields.size() >= 5) {
                auto opts = parse_key_values_strict(fields[4], loc, {
                    "speed", "stabilize", "layout", "filter", "fade_in", "fade_out",
                    "gain", "mute_audio", "mute_music", "polish", "clock",
                    "radius", "shift", "angle", "strength", "zoom"
                });
                if (!opts) return abort_with(std::move(opts.error()));
                if (auto st = read_number_option(*opts, "speed", loc, c.speed); !st) return abort_with(std::move(st.error()));
                if (c.speed <= 0.0) return abort_with(std::format("{}: clip speed must be greater than 0", loc));
                if (auto it = opts->find("stabilize"); it != opts->end()) {
                    std::string sv = to_lower(it->second);
                    if (sv != "gimbal" && sv != "raw") return abort_with(std::format("{}: invalid stabilize '{}'", loc, it->second));
                    c.stabilization = std::move(sv);
                }
                if (auto it = opts->find("layout"); it != opts->end()) {
                    if (auto st = parse_layout_name(it->second, loc, true, c.layout); !st) return abort_with(std::move(st.error()));
                }
                if (auto it = opts->find("filter"); it != opts->end()) c.filter = it->second;
                if (auto st = apply_fade_options(*opts, loc, c.fade_in, c.fade_out); !st) return abort_with(std::move(st.error()));

                double gain = 0.0;
                bool has_gain = false;
                if (auto st = read_number_option_flag(*opts, "gain", loc, gain, has_gain); !st) return abort_with(std::move(st.error()));
                if (has_gain) c.gain_db = gain;

                if (auto st = read_bool_option(*opts, "mute_audio", loc, c.mute_audio); !st) return abort_with(std::move(st.error()));
                if (auto st = read_bool_option(*opts, "mute_music", loc, c.mute_music); !st) return abort_with(std::move(st.error()));
                if (auto st = read_bool_option(*opts, "polish", loc, c.polish_audio); !st) return abort_with(std::move(st.error()));
                if (auto it = opts->find("clock"); it != opts->end()) {
                    if (auto p = parse_bool(it->second, loc + " clock")) c.show_clock = *p;
                    else { c.show_clock = true; c.clock_text = it->second; }
                }
                if (auto st = read_number_option_flag(*opts, "radius",   loc, c.gimbal.radius,    c.custom_gimbal); !st) return abort_with(std::move(st.error()));
                if (auto st = read_number_option_flag(*opts, "shift",    loc, c.gimbal.max_shift, c.custom_gimbal); !st) return abort_with(std::move(st.error()));
                if (auto st = read_number_option_flag(*opts, "angle",    loc, c.gimbal.max_angle, c.custom_gimbal); !st) return abort_with(std::move(st.error()));
                if (auto st = read_number_option_flag(*opts, "strength", loc, c.gimbal.strength,  c.custom_gimbal); !st) return abort_with(std::move(st.error()));
                if (auto st = read_number_option_flag(*opts, "zoom",     loc, c.gimbal.zoom,      c.custom_gimbal); !st) return abort_with(std::move(st.error()));
            }
            if (auto st = register_clip(std::move(c), loc); !st) return abort_with(std::move(st.error()));
        } else if (keyword == "censor" && fields.size() >= 3) {
            auto start = parse_number<double>(fields[1], loc + " censor start");
            auto duration = parse_number<double>(fields[2], loc + " censor duration");
            if (!start) return abort_with(std::move(start.error()));
            if (!duration) return abort_with(std::move(duration.error()));
            if (*start < 0.0 || *duration <= 0.0) return abort_with(std::format("{}: invalid censor span", loc));
            pending_censors.push_back({fields[0], {*start, *duration}, loc});
        } else if (keyword == "subtitle" && fields.size() >= 5) {
            auto start = parse_number<double>(fields[1], loc + " subtitle start");
            auto end = parse_number<double>(fields[2], loc + " subtitle end");
            if (!start) return abort_with(std::move(start.error()));
            if (!end) return abort_with(std::move(end.error()));
            if (*start < 0.0 || (*end > 0.0 && *end <= *start)) return abort_with(std::format("{}: invalid subtitle time range", loc));

            subtitle_entry entry;
            entry.clip_id = fields[0];
            entry.start = *start;
            entry.end = *end;
            entry.speaker = to_upper(fields[3]);
            entry.primary_text = fields[4];
            pending_refs.push_back({loc, "subtitle", entry.clip_id});

            std::string opt_text;
            const std::initializer_list<std::string_view> keys = {"size", "y", "slot", "color", "bold", "italic"};
            split_secondary_and_options(fields, 5, keys, entry.secondary_text, opt_text);
            auto opts = parse_key_values_strict(opt_text, loc, keys);
            if (!opts) return abort_with(std::move(opts.error()));
            if (auto st = read_number_option(*opts, "size", loc, entry.font_size); !st) return abort_with(std::move(st.error()));
            if (auto st = read_number_option(*opts, "y", loc, entry.y_percent); !st) return abort_with(std::move(st.error()));
            if (auto st = read_number_option(*opts, "slot", loc, entry.slot); !st) return abort_with(std::move(st.error()));
            if (auto it = opts->find("color"); it != opts->end()) {
                auto color = parse_hex_color(it->second, loc + " subtitle color");
                if (!color) return abort_with(std::move(color.error()));
                entry.color = std::move(*color);
            }
            if (auto st = read_bool_option(*opts, "bold", loc, entry.bold); !st) return abort_with(std::move(st.error()));
            if (auto st = read_bool_option(*opts, "italic", loc, entry.italic); !st) return abort_with(std::move(st.error()));
            doc.subtitles.push_back(std::move(entry));
        } else if (keyword == "note" && fields.size() >= 6) {
            auto start = parse_number<double>(fields[1], loc + " note start");
            auto end = parse_number<double>(fields[2], loc + " note end");
            auto x_pct = parse_number<double>(fields[3], loc + " note x");
            auto y_pct = parse_number<double>(fields[4], loc + " note y");
            if (!start) return abort_with(std::move(start.error()));
            if (!end) return abort_with(std::move(end.error()));
            if (!x_pct) return abort_with(std::move(x_pct.error()));
            if (!y_pct) return abort_with(std::move(y_pct.error()));
            if (*start < 0.0 || (*end > 0.0 && *end <= *start)) return abort_with(std::format("{}: invalid note time range", loc));

            note_entry entry;
            entry.clip_id = fields[0];
            entry.start = *start;
            entry.end = *end;
            entry.x_percent = *x_pct;
            entry.y_percent = *y_pct;
            entry.primary_text = fields[5];
            entry.color = defaults.layout.style.note_color;
            entry.font_size = defaults.layout.style.note_size;
            pending_refs.push_back({loc, "note", entry.clip_id});

            std::string opt_text;
            const std::initializer_list<std::string_view> keys = {"size", "rotation", "color", "box", "bold", "italic"};
            split_secondary_and_options(fields, 6, keys, entry.secondary_text, opt_text);
            auto opts = parse_key_values_strict(opt_text, loc, keys);
            if (!opts) return abort_with(std::move(opts.error()));
            if (auto st = read_number_option(*opts, "size", loc, entry.font_size); !st) return abort_with(std::move(st.error()));
            if (auto st = read_number_option(*opts, "rotation", loc, entry.rotation); !st) return abort_with(std::move(st.error()));
            if (auto it = opts->find("color"); it != opts->end()) {
                auto color = parse_hex_color(it->second, loc + " note color");
                if (!color) return abort_with(std::move(color.error()));
                entry.color = std::move(*color);
            }
            if (auto st = read_bool_option(*opts, "box", loc, entry.boxed); !st) return abort_with(std::move(st.error()));
            if (auto st = read_bool_option(*opts, "bold", loc, entry.bold); !st) return abort_with(std::move(st.error()));
            if (auto st = read_bool_option(*opts, "italic", loc, entry.italic); !st) return abort_with(std::move(st.error()));
            doc.notes.push_back(std::move(entry));
        } else if (keyword == "music" && fields.size() >= 5) {
            auto src_start = parse_number<double>(fields[3], loc + " music start");
            auto volume = parse_number<double>(fields[4], loc + " music volume");
            if (!src_start) return abort_with(std::move(src_start.error()));
            if (!volume) return abort_with(std::move(volume.error()));
            if (*src_start < 0.0) return abort_with(std::format("{}: music start cannot be negative", loc));

            double fade_in = 0.6, fade_out = 1.2;
            if (fields.size() >= 6) {
                auto p = parse_number<double>(fields[5], loc + " music fade_in");
                if (!p) return abort_with(std::move(p.error()));
                fade_in = std::max(0.0, *p);
            }
            if (fields.size() >= 7) {
                auto p = parse_number<double>(fields[6], loc + " music fade_out");
                if (!p) return abort_with(std::move(p.error()));
                fade_out = std::max(0.0, *p);
            }
            doc.music.push_back(music_entry{fields[0], fields[1], fields[2], *src_start, *volume, fade_in, fade_out});
        } else if (keyword == "sfx" && fields.size() >= 3) {
            auto start = parse_number<double>(fields[1], loc + " sfx start");
            if (!start) return abort_with(std::move(start.error()));
            if (*start < 0.0) return abort_with(std::format("{}: sfx start cannot be negative", loc));

            sfx_entry entry;
            entry.clip_id = fields[0];
            entry.start = *start;
            entry.path = fields[2];
            pending_refs.push_back({loc, "sfx", entry.clip_id});
            if (fields.size() >= 4) {
                auto opts = parse_key_values_strict(fields[3], loc, {"source_start", "duration", "gain", "fade_in", "fade_out"});
                if (!opts) return abort_with(std::move(opts.error()));
                if (auto st = apply_audio_options(*opts, loc, entry.source_start, entry.duration,
                                                  entry.gain_db, entry.fade_in, entry.fade_out); !st) {
                    return abort_with(std::move(st.error()));
                }
            }
            doc.sfx.push_back(std::move(entry));
        } else if (keyword == "voiceover" && fields.size() >= 3) {
            auto start = parse_number<double>(fields[1], loc + " voiceover start");
            if (!start) return abort_with(std::move(start.error()));
            if (*start < 0.0) return abort_with(std::format("{}: voiceover start cannot be negative", loc));

            voiceover_entry entry;
            entry.clip_id = fields[0];
            entry.start = *start;
            entry.path = fields[2];
            pending_refs.push_back({loc, "voiceover", entry.clip_id});
            if (fields.size() >= 4) {
                auto opts = parse_key_values_strict(fields[3], loc, {"source_start", "duration", "gain", "fade_in", "fade_out", "polish"});
                if (!opts) return abort_with(std::move(opts.error()));
                if (auto st = apply_audio_options(*opts, loc, entry.source_start, entry.duration,
                                                  entry.gain_db, entry.fade_in, entry.fade_out); !st) {
                    return abort_with(std::move(st.error()));
                }
                if (auto st = read_bool_option(*opts, "polish", loc, entry.polish); !st) return abort_with(std::move(st.error()));
            }
            doc.voiceovers.push_back(std::move(entry));
        } else {
            return abort_with(std::format("{}: unrecognized or incomplete line '{}'", loc, line));
        }
        return true;
    });

    if (!error_msg.empty()) return fail(std::move(error_msg));

    for (const auto& censor : pending_censors) {
        if (auto it = clip_index.find(censor.clip_id); it == clip_index.end()) {
            emit(diag_level::warn, "{}: censor references unknown clip '{}'", censor.location, censor.clip_id);
        } else {
            doc.clips[it->second].censors.push_back(censor.span);
        }
    }
    for (const auto& ref : pending_refs) {
        if (!clip_index.contains(ref.clip_id)) {
            emit(diag_level::warn, "{}: {} references unknown clip '{}'", ref.location, ref.kind, ref.clip_id);
        }
    }
    return doc;
}
