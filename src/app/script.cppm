export module app.script;

import std;
import core.text;
import core.system;
import media.project;
import media.gimbal;

export enum class ClipKind {
    Video,
    Photo,
    Card
};

export struct CensorSpan {
    double start = 0.0;
    double duration = 0.0;
};

export struct AudioSettings {
    double duck_db = -11.5;
    double threshold_db = -34.0;
};

export struct Clip {
    ClipKind kind = ClipKind::Video;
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
    GimbalSettings gimbal;
    std::vector<CensorSpan> censors;
};

export struct SubtitleEntry {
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

export struct NoteEntry {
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

export struct MusicEntry {
    std::string path;
    std::string from_clip_id;
    std::string to_clip_id;
    double source_start = 0.0;
    double volume_db = -7.0;
    double fade_in = 0.6;
    double fade_out = 1.2;
};

export struct SfxEntry {
    std::string clip_id;
    std::string path;
    double start = 0.0;
    double source_start = 0.0;
    double duration = 0.0;
    double gain_db = 0.0;
    double fade_in = 0.0;
    double fade_out = 0.0;
};

export struct VoiceoverEntry {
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

export struct ScriptDocument {
    std::string aspect = "16:9";
    std::string vertical_layout = "journal";
    AudioSettings audio;
    KeyValueMap speakers;
    std::vector<Clip> clips;
    std::vector<SubtitleEntry> subtitles;
    std::vector<NoteEntry> notes;
    std::vector<MusicEntry> music;
    std::vector<SfxEntry> sfx;
    std::vector<VoiceoverEntry> voiceovers;
};

Status apply_fade_options(const KeyValueMap& options,
                          std::string_view location,
                          double& fade_in,
                          double& fade_out) {
    if (auto found = options.find("fade_in"); found != options.end()) {
        auto parsed = parse_number<double>(found->second, std::format("{} fade_in", location));
        if (!parsed) return fail(std::move(parsed.error()));
        fade_in = std::max(0.0, *parsed);
    }
    if (auto found = options.find("fade_out"); found != options.end()) {
        auto parsed = parse_number<double>(found->second, std::format("{} fade_out", location));
        if (!parsed) return fail(std::move(parsed.error()));
        fade_out = std::max(0.0, *parsed);
    }
    return {};
}

Status apply_audio_entry_options(const KeyValueMap& options,
                                 std::string_view location,
                                 std::string_view label,
                                 double& source_start,
                                 double& duration,
                                 double& gain_db,
                                 double& fade_in,
                                 double& fade_out) {
    if (auto found = options.find("source_start"); found != options.end()) {
        auto parsed = parse_number<double>(found->second, std::format("{} {} source_start", location, label));
        if (!parsed) return fail(std::move(parsed.error()));
        source_start = std::max(0.0, *parsed);
    }
    if (auto found = options.find("duration"); found != options.end()) {
        auto parsed = parse_number<double>(found->second, std::format("{} {} duration", location, label));
        if (!parsed) return fail(std::move(parsed.error()));
        duration = std::max(0.0, *parsed);
    }
    if (auto found = options.find("gain"); found != options.end()) {
        auto parsed = parse_number<double>(found->second, std::format("{} {} gain", location, label));
        if (!parsed) return fail(std::move(parsed.error()));
        gain_db = *parsed;
    }
    return apply_fade_options(options, location, fade_in, fade_out);
}

export Result<ScriptDocument> load_script(const std::filesystem::path& path,
                                          const KeyValueMap& default_speakers,
                                          const EngineDefaults& defaults = {}) {
    auto content = read_text(path);
    if (!content) return fail(std::move(content.error()));

    ScriptDocument document;
    document.audio.duck_db = defaults.audio_duck_db;
    document.audio.threshold_db = defaults.audio_threshold_db;
    document.speakers = default_speakers;
    if (!document.speakers.contains("GROUP")) document.speakers["GROUP"] = "#FFFFFF";

    struct PendingCensor {
        std::string clip_id;
        CensorSpan span;
        std::string location;
    };
    struct PendingRef {
        std::string location;
        std::string kind;
        std::string clip_id;
    };

    std::unordered_map<std::string, std::size_t> clip_index;
    std::vector<PendingCensor> pending_censors;
    std::vector<PendingRef> pending_refs;
    std::istringstream stream(*content);
    int line_number = 0;

    auto register_clip = [&](Clip clip, std::string_view location) -> Status {
        if (clip.id.empty()) return fail(std::format("{}: empty clip id", location));
        if (clip.id == "." || clip.id == ".." ||
            clip.id.find_first_of("<>:\"/\\|?*") != std::string::npos ||
            std::ranges::any_of(clip.id, [](unsigned char ch) { return ch < 32; })) {
            return fail(std::format("{}: invalid clip id '{}' (unsafe filename characters)", location, clip.id));
        }
        if (clip_index.contains(clip.id)) {
            return fail(std::format("{}: duplicate clip id '{}'", location, clip.id));
        }
        clip_index[clip.id] = document.clips.size();
        document.clips.push_back(std::move(clip));
        return {};
    };

    for (std::string raw_line; std::getline(stream, raw_line);) {
        ++line_number;
        std::string line = trim(raw_line);
        if (line.empty() || line[0] == '#') continue;

        std::string location = std::format("{}:{}", to_utf8(path.filename()), line_number);
        auto separator = line.find_first_of(" \t");
        if (separator == std::string::npos) {
            return fail(std::format("{}: malformed line '{}'", location, line));
        }

        std::string keyword = to_lower(line.substr(0, separator));
        std::string remainder = trim(std::string_view(line).substr(separator + 1));
        auto fields = split(remainder, '|');

        if (keyword == "target") {
            if (fields.size() >= 1 && !fields[0].empty()) {
                if (fields[0] != "16:9" && fields[0] != "9:16") {
                    return fail(std::format("{}: invalid target aspect '{}' (expected 16:9 or 9:16)", location, fields[0]));
                }
                document.aspect = fields[0];
            }
            if (fields.size() >= 2 && !fields[1].empty()) {
                std::string vl = to_lower(fields[1]);
                if (vl != "journal" && vl != "blur" && vl != "full") {
                    return fail(std::format("{}: invalid vertical layout '{}' (expected journal, blur, or full)", location, fields[1]));
                }
                document.vertical_layout = std::move(vl);
            }
        } else if (keyword == "speaker" && fields.size() >= 2) {
            document.speakers[to_upper(fields[0])] = fields[1];
        } else if (keyword == "audio") {
            auto options = parse_key_values(remainder);
            if (options.contains("duck")) {
                auto parsed = parse_number<double>(options["duck"], location + " audio duck");
                if (!parsed) return fail(std::move(parsed.error()));
                document.audio.duck_db = *parsed;
            }
            if (options.contains("threshold")) {
                auto parsed = parse_number<double>(options["threshold"], location + " audio threshold");
                if (!parsed) return fail(std::move(parsed.error()));
                document.audio.threshold_db = *parsed;
            }
        } else if (keyword == "card" && fields.size() >= 4) {
            auto duration = parse_number<double>(fields[1], location + " card duration");
            if (!duration) return fail(std::move(duration.error()));

            Clip clip;
            clip.kind = ClipKind::Card;
            clip.id = fields[0];
            clip.duration = *duration;
            clip.background_color = fields[2].empty() ? defaults.card_bg : fields[2];
            clip.title = fields[3];

            std::string option_text;
            if (fields.size() >= 5) {
                if (fields.size() == 5 && is_key_values(fields[4])) {
                    option_text = fields[4];
                } else {
                    clip.subtitle = fields[4];
                    if (fields.size() >= 6) option_text = fields[5];
                }
            }

            if (auto status = apply_fade_options(parse_key_values(option_text), location, clip.fade_in, clip.fade_out);
                !status) {
                return fail(std::move(status.error()));
            }
            if (auto status = register_clip(std::move(clip), location); !status) {
                return fail(std::move(status.error()));
            }
        } else if (keyword == "photo" && fields.size() >= 3) {
            auto duration = parse_number<double>(fields[2], location + " photo duration");
            if (!duration) return fail(std::move(duration.error()));

            Clip clip;
            clip.kind = ClipKind::Photo;
            clip.id = fields[0];
            clip.source = fields[1];
            clip.duration = *duration;
            if (fields.size() >= 4) {
                auto options = parse_key_values(fields[3]);
                if (options.contains("layout")) {
                    std::string lv = to_lower(options["layout"]);
                    if (lv != "inherit" && lv != "journal" && lv != "blur" && lv != "full") {
                        return fail(std::format("{}: invalid photo layout '{}' (expected inherit, journal, blur, or full)", location, options["layout"]));
                    }
                    clip.layout = std::move(lv);
                }
                if (options.contains("filter")) clip.filter = options["filter"];
                if (auto status = apply_fade_options(options, location, clip.fade_in, clip.fade_out); !status) {
                    return fail(std::move(status.error()));
                }
            }

            if (auto status = register_clip(std::move(clip), location); !status) {
                return fail(std::move(status.error()));
            }
        } else if (keyword == "clip" && fields.size() >= 4) {
            auto start = parse_number<double>(fields[2], location + " clip start");
            auto end = parse_number<double>(fields[3], location + " clip end");
            if (!start) return fail(std::move(start.error()));
            if (!end) return fail(std::move(end.error()));
            if (*end <= *start) {
                return fail(std::format("{}: clip end must be greater than start", location));
            }

            Clip clip;
            clip.id = fields[0];
            clip.source = fields[1];
            clip.start = *start;
            clip.end = *end;
            clip.gimbal = default_gimbal_settings(defaults);

            if (fields.size() >= 5) {
                auto options = parse_key_values(fields[4]);
                if (options.contains("speed")) {
                    auto parsed = parse_number<double>(options["speed"], location + " speed");
                    if (!parsed) return fail(std::move(parsed.error()));
                    if (*parsed <= 0.0) {
                        return fail(std::format("{}: clip speed must be greater than 0", location));
                    }
                    clip.speed = *parsed;
                }
                if (options.contains("stabilize")) {
                    std::string sv = to_lower(options["stabilize"]);
                    if (sv != "gimbal" && sv != "raw") {
                        return fail(std::format("{}: invalid stabilize '{}' (expected gimbal or raw)", location, options["stabilize"]));
                    }
                    clip.stabilization = std::move(sv);
                }
                if (options.contains("layout")) {
                    std::string lv = to_lower(options["layout"]);
                    if (lv != "inherit" && lv != "journal" && lv != "blur" && lv != "full") {
                        return fail(std::format("{}: invalid layout '{}' (expected inherit, journal, blur, or full)", location, options["layout"]));
                    }
                    clip.layout = std::move(lv);
                }
                if (options.contains("filter")) clip.filter = options["filter"];
                if (auto status = apply_fade_options(options, location, clip.fade_in, clip.fade_out); !status) {
                    return fail(std::move(status.error()));
                }
                if (options.contains("gain")) {
                    auto parsed = parse_number<double>(options["gain"], location + " gain");
                    if (!parsed) return fail(std::move(parsed.error()));
                    clip.gain_db = *parsed;
                }
                if (options.contains("mute_audio")) {
                    auto parsed = parse_bool_option(options["mute_audio"], location + " mute_audio");
                    if (!parsed) return fail(std::move(parsed.error()));
                    clip.mute_audio = *parsed;
                }
                if (options.contains("mute_music")) {
                    auto parsed = parse_bool_option(options["mute_music"], location + " mute_music");
                    if (!parsed) return fail(std::move(parsed.error()));
                    clip.mute_music = *parsed;
                }
                if (options.contains("polish")) {
                    auto parsed = parse_bool_option(options["polish"], location + " polish");
                    if (!parsed) return fail(std::move(parsed.error()));
                    clip.polish_audio = *parsed;
                }
                if (options.contains("clock")) {
                    if (auto parsed = parse_bool_option(options["clock"], location + " clock")) {
                        clip.show_clock = *parsed;
                    } else {
                        clip.show_clock = true;
                        clip.clock_text = options["clock"];
                    }
                }
                if (options.contains("radius")) {
                    auto parsed = parse_number<int>(options["radius"], location + " radius");
                    if (!parsed) return fail(std::move(parsed.error()));
                    clip.gimbal.radius = *parsed;
                    clip.custom_gimbal = true;
                }
                if (options.contains("shift")) {
                    auto parsed = parse_number<double>(options["shift"], location + " shift");
                    if (!parsed) return fail(std::move(parsed.error()));
                    clip.gimbal.max_shift = *parsed;
                    clip.custom_gimbal = true;
                }
                if (options.contains("angle")) {
                    auto parsed = parse_number<double>(options["angle"], location + " angle");
                    if (!parsed) return fail(std::move(parsed.error()));
                    clip.gimbal.max_angle = *parsed;
                    clip.custom_gimbal = true;
                }
                if (options.contains("strength")) {
                    auto parsed = parse_number<double>(options["strength"], location + " strength");
                    if (!parsed) return fail(std::move(parsed.error()));
                    clip.gimbal.strength = *parsed;
                    clip.custom_gimbal = true;
                }
                if (options.contains("zoom")) {
                    auto parsed = parse_number<double>(options["zoom"], location + " zoom");
                    if (!parsed) return fail(std::move(parsed.error()));
                    clip.gimbal.zoom = *parsed;
                    clip.custom_gimbal = true;
                }
            }

            if (auto status = register_clip(std::move(clip), location); !status) {
                return fail(std::move(status.error()));
            }
        } else if (keyword == "censor" && fields.size() >= 3) {
            auto start = parse_number<double>(fields[1], location + " censor start");
            auto duration = parse_number<double>(fields[2], location + " censor duration");
            if (!start) return fail(std::move(start.error()));
            if (!duration) return fail(std::move(duration.error()));
            pending_censors.push_back({fields[0], {*start, *duration}, location});
        } else if (keyword == "subtitle" && fields.size() >= 5) {
            auto start = parse_number<double>(fields[1], location + " subtitle start");
            auto end = parse_number<double>(fields[2], location + " subtitle end");
            if (!start) return fail(std::move(start.error()));
            if (!end) return fail(std::move(end.error()));

            SubtitleEntry entry;
            entry.clip_id = fields[0];
            entry.start = *start;
            entry.end = *end;
            entry.speaker = to_upper(fields[3]);
            entry.primary_text = fields[4];

            pending_refs.push_back({location, "subtitle", entry.clip_id});

            std::string option_text;
            if (fields.size() >= 6) {
                if (fields.size() == 6 && is_key_values(fields[5])) {
                    option_text = fields[5];
                } else {
                    entry.secondary_text = fields[5];
                    if (fields.size() >= 7) option_text = fields[6];
                }
            }

            auto options = parse_key_values(option_text);
            if (options.contains("size")) {
                auto parsed = parse_number<int>(options["size"], location + " subtitle size");
                if (!parsed) return fail(std::move(parsed.error()));
                entry.font_size = *parsed;
            }
            if (options.contains("y")) {
                auto parsed = parse_number<double>(options["y"], location + " subtitle y");
                if (!parsed) return fail(std::move(parsed.error()));
                entry.y_percent = *parsed;
            }
            if (options.contains("slot")) {
                auto parsed = parse_number<int>(options["slot"], location + " subtitle slot");
                if (!parsed) return fail(std::move(parsed.error()));
                entry.slot = *parsed;
            }
            if (options.contains("color")) entry.color = options["color"];
            if (options.contains("bold")) {
                auto parsed = parse_bool_option(options["bold"], location + " subtitle bold");
                if (!parsed) return fail(std::move(parsed.error()));
                entry.bold = *parsed;
            }
            if (options.contains("italic")) {
                auto parsed = parse_bool_option(options["italic"], location + " subtitle italic");
                if (!parsed) return fail(std::move(parsed.error()));
                entry.italic = *parsed;
            }
            document.subtitles.push_back(std::move(entry));
        } else if (keyword == "note" && fields.size() >= 6) {
            auto start = parse_number<double>(fields[1], location + " note start");
            auto end = parse_number<double>(fields[2], location + " note end");
            auto x_percent = parse_number<double>(fields[3], location + " note x");
            auto y_percent = parse_number<double>(fields[4], location + " note y");
            if (!start) return fail(std::move(start.error()));
            if (!end) return fail(std::move(end.error()));
            if (!x_percent) return fail(std::move(x_percent.error()));
            if (!y_percent) return fail(std::move(y_percent.error()));

            NoteEntry entry;
            entry.clip_id = fields[0];
            entry.start = *start;
            entry.end = *end;
            entry.x_percent = *x_percent;
            entry.y_percent = *y_percent;
            entry.primary_text = fields[5];
            entry.color = defaults.note_color;
            entry.font_size = defaults.note_size;

            pending_refs.push_back({location, "note", entry.clip_id});

            std::string option_text;
            if (fields.size() >= 7) {
                if (fields.size() == 7 && is_key_values(fields[6])) {
                    option_text = fields[6];
                } else {
                    entry.secondary_text = fields[6];
                    if (fields.size() >= 8) option_text = fields[7];
                }
            }

            auto options = parse_key_values(option_text);
            if (options.contains("size")) {
                auto parsed = parse_number<int>(options["size"], location + " note size");
                if (!parsed) return fail(std::move(parsed.error()));
                entry.font_size = *parsed;
            }
            if (options.contains("rotation")) {
                auto parsed = parse_number<double>(options["rotation"], location + " note rotation");
                if (!parsed) return fail(std::move(parsed.error()));
                entry.rotation = *parsed;
            }
            if (options.contains("color")) entry.color = options["color"];
            if (options.contains("box")) {
                auto parsed = parse_bool_option(options["box"], location + " note box");
                if (!parsed) return fail(std::move(parsed.error()));
                entry.boxed = *parsed;
            }
            if (options.contains("bold")) {
                auto parsed = parse_bool_option(options["bold"], location + " note bold");
                if (!parsed) return fail(std::move(parsed.error()));
                entry.bold = *parsed;
            }
            if (options.contains("italic")) {
                auto parsed = parse_bool_option(options["italic"], location + " note italic");
                if (!parsed) return fail(std::move(parsed.error()));
                entry.italic = *parsed;
            }
            document.notes.push_back(std::move(entry));
        } else if (keyword == "music" && fields.size() >= 5) {
            auto source_start = parse_number<double>(fields[3], location + " music start");
            auto volume_db = parse_number<double>(fields[4], location + " music volume");
            if (!source_start) return fail(std::move(source_start.error()));
            if (!volume_db) return fail(std::move(volume_db.error()));

            double fade_in = 0.6;
            double fade_out = 1.2;
            if (fields.size() >= 6) {
                auto parsed = parse_number<double>(fields[5], location + " music fade_in");
                if (!parsed) return fail(std::move(parsed.error()));
                fade_in = *parsed;
            }
            if (fields.size() >= 7) {
                auto parsed = parse_number<double>(fields[6], location + " music fade_out");
                if (!parsed) return fail(std::move(parsed.error()));
                fade_out = *parsed;
            }

            document.music.push_back(MusicEntry{
                fields[0], fields[1], fields[2], *source_start, *volume_db, fade_in, fade_out
            });
        } else if (keyword == "sfx" && fields.size() >= 3) {
            auto start = parse_number<double>(fields[1], location + " sfx start");
            if (!start) return fail(std::move(start.error()));

            SfxEntry entry;
            entry.clip_id = fields[0];
            entry.start = *start;
            entry.path = fields[2];

            pending_refs.push_back({location, "sfx", entry.clip_id});

            if (fields.size() >= 4) {
                auto status = apply_audio_entry_options(
                    parse_key_values(fields[3]), location, "sfx",
                    entry.source_start, entry.duration, entry.gain_db, entry.fade_in, entry.fade_out);
                if (!status) return fail(std::move(status.error()));
            }
            document.sfx.push_back(std::move(entry));
        } else if (keyword == "voiceover" && fields.size() >= 3) {
            auto start = parse_number<double>(fields[1], location + " voiceover start");
            if (!start) return fail(std::move(start.error()));

            VoiceoverEntry entry;
            entry.clip_id = fields[0];
            entry.start = *start;
            entry.path = fields[2];

            pending_refs.push_back({location, "voiceover", entry.clip_id});

            if (fields.size() >= 4) {
                auto options = parse_key_values(fields[3]);
                auto status = apply_audio_entry_options(
                    options, location, "voiceover",
                    entry.source_start, entry.duration, entry.gain_db, entry.fade_in, entry.fade_out);
                if (!status) return fail(std::move(status.error()));
                if (options.contains("polish")) {
                    auto parsed = parse_bool_option(options["polish"], location + " voiceover polish");
                    if (!parsed) return fail(std::move(parsed.error()));
                    entry.polish = *parsed;
                }
            }
            document.voiceovers.push_back(std::move(entry));
        } else {
            return fail(std::format("{}: unrecognized or incomplete line '{}'", location, line));
        }
    }

    for (const auto& censor : pending_censors) {
        auto found = clip_index.find(censor.clip_id);
        if (found == clip_index.end()) {
            std::cerr << std::format("[Warning] {}: censor references unknown clip '{}'\n", censor.location, censor.clip_id);
        } else {
            document.clips[found->second].censors.push_back(censor.span);
        }
    }
    for (const auto& ref : pending_refs) {
        if (!clip_index.contains(ref.clip_id)) {
            std::cerr << std::format("[Warning] {}: {} references unknown clip '{}'\n", ref.location, ref.kind, ref.clip_id);
        }
    }

    return document;
}
