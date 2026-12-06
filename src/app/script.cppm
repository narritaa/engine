export module app.script;

import std;
import core.text;
import core.system;
import media.project;
import media.gimbal;

export enum class clip_kind {
    video,
    photo,
    card
};

export struct censor_span {
    double start = 0.0;
    double duration = 0.0;
};

export struct audio_settings {
    double duck_db = -11.5;
    double threshold_db = -34.0;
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
status opt_num(const key_value_map& options,
               std::string_view key,
               std::string_view location,
               Number& target,
               bool* was_set = nullptr) {
    auto it = options.find(std::string(key));
    if (it == options.end()) return {};
    auto parsed = parse_number<Number>(it->second, std::format("{} {}", location, key));
    if (!parsed) return fail(std::move(parsed.error()));
    target = *parsed;
    if (was_set) *was_set = true;
    return {};
}

status opt_bool(const key_value_map& options,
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

result<std::string> parse_hex_color(std::string_view raw, std::string_view context) {
    std::string text = trim(raw);
    if (!text.empty() && text.front() == '#') text.erase(0, 1);
    if (text.size() != 6 ||
        !std::ranges::all_of(text, [](unsigned char ch) { return std::isxdigit(ch) != 0; })) {
        return fail("Invalid color '{}' ({}; expected #RRGGBB)", raw, context);
    }
    return "#" + to_upper(std::move(text));
}

status parse_layout(std::string_view raw, std::string_view location, bool allow_inherit, std::string& target) {
    std::string v = to_lower(std::string(raw));
    bool ok = (v == "journal" || v == "blur" || v == "full" || (allow_inherit && v == "inherit"));
    if (!ok) {
        return fail("{}: invalid layout '{}' (expected {}journal, blur, or full)",
                    location, raw, allow_inherit ? "inherit, " : "");
    }
    target = std::move(v);
    return {};
}

status apply_fade_options(const key_value_map& options, std::string_view location, double& fade_in, double& fade_out) {
    if (auto st = opt_num(options, "fade_in", location, fade_in); !st) return st;
    if (auto st = opt_num(options, "fade_out", location, fade_out); !st) return st;
    fade_in = std::max(0.0, fade_in);
    fade_out = std::max(0.0, fade_out);
    return {};
}

status apply_audio_entry_options(const key_value_map& options,
                                 std::string_view location,
                                 double& source_start,
                                 double& duration,
                                 double& gain_db,
                                 double& fade_in,
                                 double& fade_out) {
    if (auto st = opt_num(options, "source_start", location, source_start); !st) return st;
    if (auto st = opt_num(options, "duration", location, duration); !st) return st;
    if (auto st = opt_num(options, "gain", location, gain_db); !st) return st;
    source_start = std::max(0.0, source_start);
    duration = std::max(0.0, duration);
    return apply_fade_options(options, location, fade_in, fade_out);
}

void split_secondary_and_options(const std::vector<std::string>& fields,
                                 std::size_t secondary_index,
                                 std::initializer_list<std::string_view> allowed_keys,
                                 std::string& secondary_text,
                                 std::string& option_text) {
    if (fields.size() <= secondary_index) return;
    if (fields.size() == secondary_index + 1 && is_key_values(fields[secondary_index], allowed_keys)) {
        option_text = fields[secondary_index];
    } else {
        secondary_text = fields[secondary_index];
        if (fields.size() > secondary_index + 1) option_text = fields[secondary_index + 1];
    }
}

export result<script_document> parse_script(std::string_view content,
                                            std::string_view source_name,
                                            const key_value_map& default_speakers,
                                            const engine_defaults& defaults = {}) {
    script_document doc;
    doc.audio.duck_db = defaults.audio_duck_db;
    doc.audio.threshold_db = defaults.audio_threshold_db;
    doc.speakers = default_speakers;
    if (!doc.speakers.contains("GROUP")) doc.speakers["GROUP"] = "#FFFFFF";

    struct pending_censor { std::string clip_id; censor_span span; std::string location; };
    struct pending_ref    { std::string location; std::string kind; std::string clip_id; };

    std::unordered_map<std::string, std::size_t> clip_index;
    std::vector<pending_censor> pending_censors;
    std::vector<pending_ref> pending_refs;

    auto register_clip = [&](clip c, std::string_view location) -> status {
        if (c.id.empty()) return fail("{}: empty clip id", location);
        if (c.id == "." || c.id == ".." ||
            c.id.find_first_of("<>:\"/\\|?*") != std::string::npos ||
            std::ranges::any_of(c.id, [](unsigned char ch) { return ch < 32; })) {
            return fail("{}: invalid clip id '{}' (unsafe filename characters)", location, c.id);
        }
        if (clip_index.contains(c.id)) {
            return fail("{}: duplicate clip id '{}'", location, c.id);
        }
        clip_index[c.id] = doc.clips.size();
        doc.clips.push_back(std::move(c));
        return {};
    };

    std::istringstream stream{std::string(content)};
    int line_number = 0;

    for (std::string raw_line; std::getline(stream, raw_line);) {
        ++line_number;
        std::string line = trim(raw_line);
        if (line.empty() || line[0] == '#') continue;

        std::string location = std::format("{}:{}", source_name, line_number);
        auto sep = line.find_first_of(" \t");
        if (sep == std::string::npos) return fail("{}: malformed line '{}'", location, line);

        std::string keyword = to_lower(line.substr(0, sep));
        std::string remainder = trim(std::string_view(line).substr(sep + 1));
        auto fields = split(remainder, '|');

        if (keyword == "target") {
            if (!fields.empty() && !fields[0].empty()) {
                if (fields[0] != "16:9" && fields[0] != "9:16") {
                    return fail("{}: invalid target aspect '{}' (expected 16:9 or 9:16)", location, fields[0]);
                }
                doc.aspect = fields[0];
            }
            if (fields.size() >= 2 && !fields[1].empty()) {
                if (auto st = parse_layout(fields[1], location, false, doc.vertical_layout); !st) {
                    return fail(std::move(st.error()));
                }
            }
        } else if (keyword == "speaker" && fields.size() >= 2) {
            auto color = parse_hex_color(fields[1], location + " speaker color");
            if (!color) return fail(std::move(color.error()));
            doc.speakers[to_upper(fields[0])] = std::move(*color);
        } else if (keyword == "audio") {
            auto options = parse_key_values_strict(remainder, location, {"duck", "threshold"});
            if (!options) return fail(std::move(options.error()));
            if (auto st = opt_num(*options, "duck", location, doc.audio.duck_db); !st) return fail(std::move(st.error()));
            if (auto st = opt_num(*options, "threshold", location, doc.audio.threshold_db); !st) return fail(std::move(st.error()));
        } else if (keyword == "card" && fields.size() >= 4) {
            auto duration = parse_number<double>(fields[1], location + " card duration");
            if (!duration) return fail(std::move(duration.error()));
            if (*duration <= 0.0) return fail("{}: card duration must be greater than 0", location);

            auto bg = parse_hex_color(fields[2].empty() ? std::string_view(defaults.card_bg) : std::string_view(fields[2]),
                                      location + " card color");
            if (!bg) return fail(std::move(bg.error()));

            clip c;
            c.kind = clip_kind::card;
            c.id = fields[0];
            c.duration = *duration;
            c.background_color = std::move(*bg);
            c.title = fields[3];

            std::string option_text;
            const std::initializer_list<std::string_view> card_keys = {"fade_in", "fade_out"};
            split_secondary_and_options(fields, 4, card_keys, c.subtitle, option_text);

            auto options = parse_key_values_strict(option_text, location, card_keys);
            if (!options) return fail(std::move(options.error()));
            if (auto st = apply_fade_options(*options, location, c.fade_in, c.fade_out); !st) return fail(std::move(st.error()));
            if (auto st = register_clip(std::move(c), location); !st) return fail(std::move(st.error()));
        } else if (keyword == "photo" && fields.size() >= 3) {
            auto duration = parse_number<double>(fields[2], location + " photo duration");
            if (!duration) return fail(std::move(duration.error()));
            if (*duration <= 0.0) return fail("{}: photo duration must be greater than 0", location);

            clip c;
            c.kind = clip_kind::photo;
            c.id = fields[0];
            c.source = fields[1];
            c.duration = *duration;

            if (fields.size() >= 4) {
                auto options = parse_key_values_strict(fields[3], location, {"layout", "filter", "fade_in", "fade_out"});
                if (!options) return fail(std::move(options.error()));
                if (auto it = options->find("layout"); it != options->end()) {
                    if (auto st = parse_layout(it->second, location, true, c.layout); !st) return fail(std::move(st.error()));
                }
                if (auto it = options->find("filter"); it != options->end()) c.filter = it->second;
                if (auto st = apply_fade_options(*options, location, c.fade_in, c.fade_out); !st) return fail(std::move(st.error()));
            }
            if (auto st = register_clip(std::move(c), location); !st) return fail(std::move(st.error()));
        } else if (keyword == "clip" && fields.size() >= 4) {
            auto start = parse_number<double>(fields[2], location + " clip start");
            auto end = parse_number<double>(fields[3], location + " clip end");
            if (!start) return fail(std::move(start.error()));
            if (!end) return fail(std::move(end.error()));
            if (*start < 0.0) return fail("{}: clip start cannot be negative", location);
            if (*end <= *start) return fail("{}: clip end must be greater than start", location);

            clip c;
            c.id = fields[0];
            c.source = fields[1];
            c.start = *start;
            c.end = *end;
            c.gimbal = default_gimbal_settings(defaults);

            if (fields.size() >= 5) {
                auto options = parse_key_values_strict(fields[4], location, {
                    "speed", "stabilize", "layout", "filter", "fade_in", "fade_out",
                    "gain", "mute_audio", "mute_music", "polish", "clock",
                    "radius", "shift", "angle", "strength", "zoom"
                });
                if (!options) return fail(std::move(options.error()));

                if (auto st = opt_num(*options, "speed", location, c.speed); !st) return fail(std::move(st.error()));
                if (c.speed <= 0.0) return fail("{}: clip speed must be greater than 0", location);

                if (auto it = options->find("stabilize"); it != options->end()) {
                    std::string sv = to_lower(it->second);
                    if (sv != "gimbal" && sv != "raw") {
                        return fail("{}: invalid stabilize '{}' (expected gimbal or raw)", location, it->second);
                    }
                    c.stabilization = std::move(sv);
                }
                if (auto it = options->find("layout"); it != options->end()) {
                    if (auto st = parse_layout(it->second, location, true, c.layout); !st) return fail(std::move(st.error()));
                }
                if (auto it = options->find("filter"); it != options->end()) c.filter = it->second;
                if (auto st = apply_fade_options(*options, location, c.fade_in, c.fade_out); !st) return fail(std::move(st.error()));

                double gain = 0.0;
                bool has_gain = false;
                if (auto st = opt_num(*options, "gain", location, gain, &has_gain); !st) return fail(std::move(st.error()));
                if (has_gain) c.gain_db = gain;

                if (auto st = opt_bool(*options, "mute_audio", location, c.mute_audio); !st) return fail(std::move(st.error()));
                if (auto st = opt_bool(*options, "mute_music", location, c.mute_music); !st) return fail(std::move(st.error()));
                if (auto st = opt_bool(*options, "polish", location, c.polish_audio); !st) return fail(std::move(st.error()));

                if (auto it = options->find("clock"); it != options->end()) {
                    if (auto parsed = parse_bool(it->second, location + " clock")) {
                        c.show_clock = *parsed;
                    } else {
                        c.show_clock = true;
                        c.clock_text = it->second;
                    }
                }

                if (auto st = opt_num(*options, "radius",   location, c.gimbal.radius,    &c.custom_gimbal); !st) return fail(std::move(st.error()));
                if (auto st = opt_num(*options, "shift",    location, c.gimbal.max_shift, &c.custom_gimbal); !st) return fail(std::move(st.error()));
                if (auto st = opt_num(*options, "angle",    location, c.gimbal.max_angle, &c.custom_gimbal); !st) return fail(std::move(st.error()));
                if (auto st = opt_num(*options, "strength", location, c.gimbal.strength,  &c.custom_gimbal); !st) return fail(std::move(st.error()));
                if (auto st = opt_num(*options, "zoom",     location, c.gimbal.zoom,      &c.custom_gimbal); !st) return fail(std::move(st.error()));
            }
            if (auto st = register_clip(std::move(c), location); !st) return fail(std::move(st.error()));
        } else if (keyword == "censor" && fields.size() >= 3) {
            auto start = parse_number<double>(fields[1], location + " censor start");
            auto duration = parse_number<double>(fields[2], location + " censor duration");
            if (!start) return fail(std::move(start.error()));
            if (!duration) return fail(std::move(duration.error()));
            if (*start < 0.0 || *duration <= 0.0) return fail("{}: invalid censor span", location);
            pending_censors.push_back({fields[0], {*start, *duration}, location});
        } else if (keyword == "subtitle" && fields.size() >= 5) {
            auto start = parse_number<double>(fields[1], location + " subtitle start");
            auto end = parse_number<double>(fields[2], location + " subtitle end");
            if (!start) return fail(std::move(start.error()));
            if (!end) return fail(std::move(end.error()));
            if (*start < 0.0 || (*end > 0.0 && *end <= *start)) return fail("{}: invalid subtitle time range", location);

            subtitle_entry entry;
            entry.clip_id = fields[0];
            entry.start = *start;
            entry.end = *end;
            entry.speaker = to_upper(fields[3]);
            entry.primary_text = fields[4];
            pending_refs.push_back({location, "subtitle", entry.clip_id});

            std::string option_text;
            const std::initializer_list<std::string_view> sub_keys = {"size", "y", "slot", "color", "bold", "italic"};
            split_secondary_and_options(fields, 5, sub_keys, entry.secondary_text, option_text);

            auto options = parse_key_values_strict(option_text, location, sub_keys);
            if (!options) return fail(std::move(options.error()));
            if (auto st = opt_num(*options, "size", location, entry.font_size); !st) return fail(std::move(st.error()));
            if (auto st = opt_num(*options, "y", location, entry.y_percent); !st) return fail(std::move(st.error()));
            if (auto st = opt_num(*options, "slot", location, entry.slot); !st) return fail(std::move(st.error()));
            if (auto it = options->find("color"); it != options->end()) {
                auto color = parse_hex_color(it->second, location + " subtitle color");
                if (!color) return fail(std::move(color.error()));
                entry.color = std::move(*color);
            }
            if (auto st = opt_bool(*options, "bold", location, entry.bold); !st) return fail(std::move(st.error()));
            if (auto st = opt_bool(*options, "italic", location, entry.italic); !st) return fail(std::move(st.error()));
            doc.subtitles.push_back(std::move(entry));
        } else if (keyword == "note" && fields.size() >= 6) {
            auto start = parse_number<double>(fields[1], location + " note start");
            auto end = parse_number<double>(fields[2], location + " note end");
            auto x_pct = parse_number<double>(fields[3], location + " note x");
            auto y_pct = parse_number<double>(fields[4], location + " note y");
            if (!start) return fail(std::move(start.error()));
            if (!end) return fail(std::move(end.error()));
            if (!x_pct) return fail(std::move(x_pct.error()));
            if (!y_pct) return fail(std::move(y_pct.error()));
            if (*start < 0.0 || (*end > 0.0 && *end <= *start)) return fail("{}: invalid note time range", location);

            note_entry entry;
            entry.clip_id = fields[0];
            entry.start = *start;
            entry.end = *end;
            entry.x_percent = *x_pct;
            entry.y_percent = *y_pct;
            entry.primary_text = fields[5];
            entry.color = defaults.note_color;
            entry.font_size = defaults.note_size;
            pending_refs.push_back({location, "note", entry.clip_id});

            std::string option_text;
            const std::initializer_list<std::string_view> note_keys = {"size", "rotation", "color", "box", "bold", "italic"};
            split_secondary_and_options(fields, 6, note_keys, entry.secondary_text, option_text);

            auto options = parse_key_values_strict(option_text, location, note_keys);
            if (!options) return fail(std::move(options.error()));
            if (auto st = opt_num(*options, "size", location, entry.font_size); !st) return fail(std::move(st.error()));
            if (auto st = opt_num(*options, "rotation", location, entry.rotation); !st) return fail(std::move(st.error()));
            if (auto it = options->find("color"); it != options->end()) {
                auto color = parse_hex_color(it->second, location + " note color");
                if (!color) return fail(std::move(color.error()));
                entry.color = std::move(*color);
            }
            if (auto st = opt_bool(*options, "box", location, entry.boxed); !st) return fail(std::move(st.error()));
            if (auto st = opt_bool(*options, "bold", location, entry.bold); !st) return fail(std::move(st.error()));
            if (auto st = opt_bool(*options, "italic", location, entry.italic); !st) return fail(std::move(st.error()));
            doc.notes.push_back(std::move(entry));
        } else if (keyword == "music" && fields.size() >= 5) {
            auto src_start = parse_number<double>(fields[3], location + " music start");
            auto volume_db = parse_number<double>(fields[4], location + " music volume");
            if (!src_start) return fail(std::move(src_start.error()));
            if (!volume_db) return fail(std::move(volume_db.error()));
            if (*src_start < 0.0) return fail("{}: music start cannot be negative", location);

            double fade_in = 0.6;
            double fade_out = 1.2;
            if (fields.size() >= 6) {
                auto parsed = parse_number<double>(fields[5], location + " music fade_in");
                if (!parsed) return fail(std::move(parsed.error()));
                fade_in = std::max(0.0, *parsed);
            }
            if (fields.size() >= 7) {
                auto parsed = parse_number<double>(fields[6], location + " music fade_out");
                if (!parsed) return fail(std::move(parsed.error()));
                fade_out = std::max(0.0, *parsed);
            }
            doc.music.push_back(music_entry{fields[0], fields[1], fields[2], *src_start, *volume_db, fade_in, fade_out});
        } else if (keyword == "sfx" && fields.size() >= 3) {
            auto start = parse_number<double>(fields[1], location + " sfx start");
            if (!start) return fail(std::move(start.error()));
            if (*start < 0.0) return fail("{}: sfx start cannot be negative", location);

            sfx_entry entry;
            entry.clip_id = fields[0];
            entry.start = *start;
            entry.path = fields[2];
            pending_refs.push_back({location, "sfx", entry.clip_id});

            if (fields.size() >= 4) {
                auto options = parse_key_values_strict(fields[3], location, {"source_start", "duration", "gain", "fade_in", "fade_out"});
                if (!options) return fail(std::move(options.error()));
                if (auto st = apply_audio_entry_options(*options, location, entry.source_start, entry.duration,
                                                        entry.gain_db, entry.fade_in, entry.fade_out); !st) {
                    return fail(std::move(st.error()));
                }
            }
            doc.sfx.push_back(std::move(entry));
        } else if (keyword == "voiceover" && fields.size() >= 3) {
            auto start = parse_number<double>(fields[1], location + " voiceover start");
            if (!start) return fail(std::move(start.error()));
            if (*start < 0.0) return fail("{}: voiceover start cannot be negative", location);

            voiceover_entry entry;
            entry.clip_id = fields[0];
            entry.start = *start;
            entry.path = fields[2];
            pending_refs.push_back({location, "voiceover", entry.clip_id});

            if (fields.size() >= 4) {
                auto options = parse_key_values_strict(fields[3], location, {"source_start", "duration", "gain", "fade_in", "fade_out", "polish"});
                if (!options) return fail(std::move(options.error()));
                if (auto st = apply_audio_entry_options(*options, location, entry.source_start, entry.duration,
                                                        entry.gain_db, entry.fade_in, entry.fade_out); !st) {
                    return fail(std::move(st.error()));
                }
                if (auto st = opt_bool(*options, "polish", location, entry.polish); !st) return fail(std::move(st.error()));
            }
            doc.voiceovers.push_back(std::move(entry));
        } else {
            return fail("{}: unrecognized or incomplete line '{}'", location, line);
        }
    }

    for (const auto& censor : pending_censors) {
        auto found = clip_index.find(censor.clip_id);
        if (found == clip_index.end()) {
            emit(diag_level::warn, "{}: censor references unknown clip '{}'", censor.location, censor.clip_id);
        } else {
            doc.clips[found->second].censors.push_back(censor.span);
        }
    }
    for (const auto& ref : pending_refs) {
        if (!clip_index.contains(ref.clip_id)) {
            emit(diag_level::warn, "{}: {} references unknown clip '{}'", ref.location, ref.kind, ref.clip_id);
        }
    }

    return doc;
}

export result<script_document> load_script(const std::filesystem::path& file_path,
                                           const key_value_map& default_speakers,
                                           const engine_defaults& defaults = {}) {
    auto content = read_text(file_path);
    if (!content) return fail(std::move(content.error()));
    return parse_script(*content, filesystem::utf8(file_path.filename()), default_speakers, defaults);
}
