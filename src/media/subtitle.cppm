export module media.subtitle;

import std;
import core.text;
import core.system;
import media.project;
import app.script;

export struct timeline_entry {
    const clip* item = nullptr;
    std::filesystem::path video_path;
    double start = 0.0;
    double end = 0.0;
    double duration = 0.0;
    std::optional<int> source_clock_seconds;
};

export struct subtitle_output {
    std::string ass;
    std::string srt;
    std::size_t event_count = 0;
};

std::string format_ass_time(double seconds) {
    long long cs = std::llround(std::max(0.0, seconds) * 100.0);
    return std::format("{}:{:02}:{:02}.{:02}", cs / 360000, (cs / 6000) % 60, (cs / 100) % 60, cs % 100);
}

std::string format_srt_time(double seconds) {
    long long ms = std::llround(std::max(0.0, seconds) * 1000.0);
    return std::format("{:02}:{:02}:{:02},{:03}", ms / 3600000, (ms / 60000) % 60, (ms / 1000) % 60, ms % 1000);
}

bool valid_hex6(std::string_view text) noexcept {
    if (text.size() != 6) return false;
    return std::ranges::all_of(text, [](unsigned char ch) { return std::isxdigit(ch) != 0; });
}

std::string hex_to_ass_bgr(std::string hex) {
    if (!hex.empty() && hex[0] == '#') hex.erase(0, 1);
    if (!valid_hex6(hex)) hex = "FFFFFF";
    return "&H00" + to_upper(hex.substr(4, 2) + hex.substr(2, 2) + hex.substr(0, 2));
}

std::string sanitize_ass_name(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (char ch : text) {
        if (ch == ',' || ch == '\r' || ch == '\n') out.push_back(' ');
        else out.push_back(ch);
    }
    return trim(out);
}

std::string escape_ass(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 8);
    for (std::size_t i = 0; i < text.size(); ++i) {
        char ch = text[i];
        if (ch == '\\') {
            out.push_back('\\');
            // Insert U+2060 Word Joiner before N/n/h so libass renders a literal backslash.
            if (i + 1 < text.size() && (text[i + 1] == 'N' || text[i + 1] == 'n' || text[i + 1] == 'h')) {
                out += "\xE2\x81\xA0";
            }
        } else if (ch == '{') {
            out += "\\{";
        } else if (ch == '}') {
            out += "\\}";
        } else if (ch == '\n') {
            out += "\\N";
        } else if (ch != '\r') {
            out.push_back(ch);
        }
    }
    return out;
}

std::string_view base_filename(std::string_view path_text) noexcept {
    auto slash = path_text.find_last_of("/\\");
    return slash == std::string_view::npos ? path_text : path_text.substr(slash + 1);
}

std::string resolve_clock_label(const timeline_entry& entry, const project_config& config) {
    const clip& c = *entry.item;
    if (!c.clock_text.empty()) return c.clock_text;

    std::optional<int> base_seconds;
    std::string filename = to_lower(std::string(base_filename(c.source)));
    if (auto found = config.start_clocks.find(filename); found != config.start_clocks.end()) {
        base_seconds = found->second;
    } else if (entry.source_clock_seconds) {
        base_seconds = *entry.source_clock_seconds;
    }

    if (!base_seconds) return {};
    int clock_seconds = (*base_seconds + int(c.start)) % 86400;
    if (clock_seconds < 0) clock_seconds += 86400;
    return std::format("{:02}:{:02}", (clock_seconds / 3600) % 24, (clock_seconds / 60) % 60);
}

export subtitle_output build_subtitles(const std::vector<timeline_entry>& timeline,
                                       const script_document& document,
                                       const project_config& config,
                                       const engine_defaults& defaults,
                                       int play_width,
                                       int play_height,
                                       bool include_srt = false) {
    bool portrait = play_height > play_width;
    std::unordered_map<std::string, const timeline_entry*> timeline_by_id;
    timeline_by_id.reserve(timeline.size());
    for (const auto& entry : timeline) {
        timeline_by_id[entry.item->id] = &entry;
    }

    int sub_size = portrait ? defaults.sub_size_portrait : defaults.sub_size_landscape;
    int clk_size = portrait ? defaults.clock_size_portrait : defaults.clock_size_landscape;
    int card_size = portrait ? defaults.card_size_portrait : defaults.card_size_landscape;
    int note_size = defaults.note_size;
    std::string font = sanitize_ass_name(defaults.font_name);

    subtitle_output result_out;
    auto& ass = result_out.ass;
    ass.reserve(4096);
    std::format_to(
        std::back_inserter(ass),
        "[Script Info]\nScriptType: v4.00+\nPlayResX: {}\nPlayResY: {}\n"
        "WrapStyle: 0\nScaledBorderAndShadow: yes\n\n[V4+ Styles]\n"
        "Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\n"
        "Style: Sub,{},{},&H00FFFFFF,&H00FFFFFF,&H000A0A0A,&H80000000,-1,0,0,0,100,100,0,0,1,3.8,1.2,2,{},{},{},1\n"
        "Style: Note,{},{},&H00D9ECF2,&H00D9ECF2,&H00101010,&H80000000,0,0,0,0,100,100,0,0,1,3.0,1.0,5,60,60,60,1\n"
        "Style: NBox,{},{},&H00D9ECF2,&H00D9ECF2,&H90101215,&H90101215,0,0,0,0,100,100,0,0,3,12,0,5,60,60,60,1\n"
        "Style: Clk,{},{},&H38FFFFFF,&H00FFFFFF,&H00101010,&H80000000,-1,0,0,0,100,100,1,0,1,2.2,0.8,9,60,{},{},1\n"
        "Style: Card,{},{},&H00FFFFFF,&H00FFFFFF,&H000A0A0A,&H80000000,-1,0,0,0,100,100,0,0,1,2.0,1.5,5,80,80,80,1\n\n"
        "[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n",
        play_width, play_height,
        font, sub_size, portrait ? 64 : 90, portrait ? 160 : 90, portrait ? 360 : 48,
        font, note_size,
        font, note_size,
        font, clk_size, portrait ? 120 : 70, portrait ? 140 : 54,
        font, card_size);

    std::vector<std::pair<double, std::string>> events;
    std::vector<std::tuple<double, double, std::string>> srt_entries;

    for (const auto& entry : timeline) {
        const clip& c = *entry.item;
        if (c.kind == clip_kind::card && (!c.title.empty() || !c.subtitle.empty())) {
            std::string body = escape_ass(c.title);
            if (!c.subtitle.empty()) {
                std::format_to(std::back_inserter(body), "\\N{{\\fs{}\\b0\\c&H0098E0FF&}}{}",
                               std::max(16, int(std::lround(card_size * 0.53))),
                               escape_ass(c.subtitle));
            }
            double start = entry.start + 0.15;
            double end = std::max(entry.start + 0.4, entry.end - 0.15);
            events.emplace_back(
                start,
                std::format("Dialogue: 5,{},{},Card,CARD,0,0,0,,{{\\an5\\pos({},{})\\fad(300,300)}}{}",
                            format_ass_time(start), format_ass_time(end),
                            play_width / 2, play_height / 2, body));
        }

        if (c.show_clock && entry.duration >= 0.6) {
            std::string label = resolve_clock_label(entry, config);
            if (!label.empty()) {
                double start = entry.start + 0.2;
                double end = std::min(entry.end - 0.1, start + std::max(0.2, defaults.clock_duration));
                events.emplace_back(
                    start,
                    std::format("Dialogue: 5,{},{},Clk,CLK,0,0,0,,{{\\fad(300,350)}}{}",
                                format_ass_time(start), format_ass_time(end), escape_ass(label)));
            }
        }
    }

    struct placed_subtitle {
        const subtitle_entry* sub = nullptr;
        double start = 0.0;
        double end = 0.0;
    };

    std::vector<placed_subtitle> placed;
    placed.reserve(document.subtitles.size());
    for (const auto& sub : document.subtitles) {
        auto found = timeline_by_id.find(sub.clip_id);
        if (found == timeline_by_id.end()) continue;
        const timeline_entry& entry = *found->second;
        double start = entry.start + std::max(0.0, sub.start);
        double end = std::min(entry.end, entry.start + (sub.end > 0.0 ? sub.end : entry.duration));
        if (end - start >= 0.25) placed.push_back({&sub, start, end});
    }

    std::ranges::sort(placed, [](const placed_subtitle& a, const placed_subtitle& b) {
        return a.start != b.start ? a.start < b.start : a.end < b.end;
    });

    double usable_width = std::max(200.0, double(play_width - (portrait ? 224 : 180)));
    auto estimate_lines = [&](std::string_view text, int fs) {
        int lines = 0;
        std::size_t pos = 0;
        while (pos <= text.size()) {
            auto nl = text.find('\n', pos);
            std::string_view seg = (nl == std::string_view::npos) ? text.substr(pos) : text.substr(pos, nl - pos);
            std::size_t chars = 0;
            for (unsigned char ch : seg) {
                if ((ch & 0xC0) != 0x80 && ch != '\r') ++chars;
            }
            lines += std::max(1, int(std::ceil(double(chars) * double(fs) * 0.52 / usable_width)));
            if (nl == std::string_view::npos) break;
            pos = nl + 1;
        }
        return std::max(1, lines);
    };

    const int min_slot_step = portrait ? 108 : 88;
    std::vector<double> slot_ends;
    std::vector<int> slot_heights;
    for (const auto& item : placed) {
        const subtitle_entry& sub = *item.sub;
        int font_size = sub.font_size > 0 ? sub.font_size : sub_size;
        int sec_size = std::max(22, int(font_size * 0.74));
        int block_height = estimate_lines(sub.primary_text, font_size) * int(std::lround(font_size * 1.25));
        if (!sub.secondary_text.empty()) {
            block_height += estimate_lines(sub.secondary_text, sec_size) * int(std::lround(sec_size * 1.25));
        }
        block_height = std::max(min_slot_step, block_height + 24);

        int slot = sub.slot;
        if (slot < 0) {
            for (std::size_t i = 0; i < slot_ends.size(); ++i) {
                if (slot_ends[i] <= item.start + 0.04) {
                    slot = int(i);
                    slot_ends[i] = item.end;
                    slot_heights[i] = block_height;
                    break;
                }
            }
            if (slot < 0) {
                if (slot_ends.size() < 3) {
                    slot = int(slot_ends.size());
                    slot_ends.push_back(item.end);
                    slot_heights.push_back(block_height);
                } else {
                    slot = 2;
                    slot_ends[2] = std::max(slot_ends[2], item.end);
                    slot_heights[2] = std::max(slot_heights[2], block_height);
                }
            }
        } else {
            slot = std::clamp(slot, 0, 2);
            if (slot_ends.size() <= std::size_t(slot)) {
                slot_ends.resize(std::size_t(slot) + 1, 0.0);
                slot_heights.resize(std::size_t(slot) + 1, min_slot_step);
            }
            slot_ends[std::size_t(slot)] = std::max(slot_ends[std::size_t(slot)], item.end);
            slot_heights[std::size_t(slot)] = block_height;
        }

        std::string color = "#FFFFFF";
        if (!sub.color.empty()) {
            color = sub.color;
        } else if (auto found = document.speakers.find(sub.speaker); found != document.speakers.end()) {
            color = found->second;
        }

        int y_offset = 0;
        for (int s = 0; s < slot; ++s) {
            bool active_below = (std::size_t(s) < slot_ends.size() && slot_ends[std::size_t(s)] > item.start + 0.04);
            y_offset += active_below ? slot_heights[std::size_t(s)] : min_slot_step;
        }
        double default_y = portrait ? defaults.sub_y_portrait : defaults.sub_y_landscape;
        double y_percent = sub.y_percent > 0.0 ? sub.y_percent : default_y;
        int y_pos = std::clamp(int(std::lround(play_height * y_percent / 100.0)) - y_offset, 80, play_height - 30);
        int x_pos = int(play_width * (portrait ? 0.46 : 0.5));

        std::string body = escape_ass(sub.primary_text);
        if (!sub.secondary_text.empty()) {
            std::format_to(std::back_inserter(body), "\\N{{\\fs{}\\b0\\i{}\\c&H00F2F2F2&}}{}",
                           sec_size, sub.italic ? 1 : 0, escape_ass(sub.secondary_text));
        }

        events.emplace_back(
            item.start,
            std::format("Dialogue: 2,{},{},Sub,{},0,0,0,,{{\\an2\\pos({},{})\\fs{}\\b{}\\i{}\\c{}&\\fad(70,70)}}{}",
                        format_ass_time(item.start), format_ass_time(item.end), sanitize_ass_name(sub.speaker),
                        x_pos, y_pos, font_size,
                        sub.bold ? 1 : 0, sub.italic ? 1 : 0,
                        hex_to_ass_bgr(color), body));

        if (include_srt) {
            std::string srt_text = sub.primary_text;
            if (!sub.secondary_text.empty()) srt_text += "\n" + sub.secondary_text;
            srt_entries.emplace_back(item.start, item.end, std::move(srt_text));
        }
    }

    for (const auto& note : document.notes) {
        auto found = timeline_by_id.find(note.clip_id);
        if (found == timeline_by_id.end()) continue;
        const timeline_entry& entry = *found->second;
        double start = entry.start + std::max(0.0, note.start);
        double end = std::min(entry.end, entry.start + (note.end > 0.0 ? note.end : entry.duration));
        if (end - start < 0.2) continue;

        std::string body = escape_ass(note.primary_text);
        if (!note.secondary_text.empty()) {
            std::format_to(std::back_inserter(body), "\\N{{\\fs{}\\b0\\i1\\c&H00E8E8E8&}}{}",
                           std::max(20, int(note.font_size * 0.78)), escape_ass(note.secondary_text));
        }

        events.emplace_back(
            start,
            std::format("Dialogue: 4,{},{},{},NOTE,0,0,0,,{{\\an5\\pos({},{})\\frz{}\\fs{}\\b{}\\i{}\\c{}&\\fad(220,260)}}{}",
                        format_ass_time(start), format_ass_time(end), note.boxed ? "NBox" : "Note",
                        int(play_width * note.x_percent / 100.0), int(play_height * note.y_percent / 100.0),
                        format_number(-note.rotation, 1), note.font_size,
                        note.bold ? 1 : 0, note.italic ? 1 : 0,
                        hex_to_ass_bgr(note.color), body));
    }

    std::ranges::stable_sort(events, [](const auto& a, const auto& b) { return a.first < b.first; });
    for (const auto& [_, line] : events) {
        ass += line;
        ass.push_back('\n');
    }

    if (include_srt) {
        auto& srt = result_out.srt;
        srt.reserve(srt_entries.size() * 64);
        for (std::size_t i = 0; i < srt_entries.size(); ++i) {
            const auto& [start, end, text] = srt_entries[i];
            std::format_to(std::back_inserter(srt), "{}\n{} --> {}\n{}\n\n",
                           i + 1, format_srt_time(start), format_srt_time(end), text);
        }
    }

    result_out.event_count = events.size();
    return result_out;
}

export result<std::size_t> write_subtitles(const std::vector<timeline_entry>& timeline,
                                           const script_document& document,
                                           const project_config& config,
                                           const engine_defaults& defaults,
                                           int play_width,
                                           int play_height,
                                           const std::filesystem::path& ass_path,
                                           const std::filesystem::path& srt_path) {
    auto built = build_subtitles(timeline, document, config, defaults, play_width, play_height, !srt_path.empty());

    if (auto st = write_text(ass_path, built.ass, true); !st) {
        return fail(std::move(st.error()));
    }
    if (!srt_path.empty()) {
        if (auto st = write_text(srt_path, built.srt, false); !st) {
            return fail(std::move(st.error()));
        }
    }
    return built.event_count;
}
