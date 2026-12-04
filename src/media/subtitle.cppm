export module media.subtitle;

import std;
import core.text;
import core.system;
import media.project;
import app.script;

export struct TimelineEntry {
    const Clip* clip = nullptr;
    std::filesystem::path video_path;
    double start = 0.0;
    double end = 0.0;
    double duration = 0.0;
    std::optional<int> source_clock_seconds;
};

std::string format_ass_time(double seconds) {
    long long centiseconds = std::llround(std::max(0.0, seconds) * 100.0);
    return std::format("{}:{:02}:{:02}.{:02}",
                       centiseconds / 360000,
                       (centiseconds / 6000) % 60,
                       (centiseconds / 100) % 60,
                       centiseconds % 100);
}

std::string format_srt_time(double seconds) {
    long long milliseconds = std::llround(std::max(0.0, seconds) * 1000.0);
    return std::format("{:02}:{:02}:{:02},{:03}",
                       milliseconds / 3600000,
                       (milliseconds / 60000) % 60,
                       (milliseconds / 1000) % 60,
                       milliseconds % 1000);
}

std::string hex_to_ass_bgr(std::string hex) {
    if (!hex.empty() && hex[0] == '#') hex.erase(0, 1);
    if (hex.size() != 6) hex = "FFFFFF";
    return "&H00" + to_upper(hex.substr(4, 2) + hex.substr(2, 2) + hex.substr(0, 2));
}

std::string escape_ass(std::string_view text) {
    std::string output;
    output.reserve(text.size() + 8);
    for (std::size_t i = 0; i < text.size(); ++i) {
        char character = text[i];
        if (character == '\\') {
            output.push_back('\\');
            // Insert U+2060 Word Joiner before N/n/h so libass renders a literal backslash.
            if (i + 1 < text.size() && (text[i + 1] == 'N' || text[i + 1] == 'n' || text[i + 1] == 'h')) {
                output += "\xE2\x81\xA0";
            }
        } else if (character == '{') {
            output += "\\{";
        } else if (character == '}') {
            output += "\\}";
        } else if (character == '\n') {
            output += "\\N";
        } else if (character != '\r') {
            output.push_back(character);
        }
    }
    return output;
}

std::string resolve_clock_label(const TimelineEntry& entry, const ProjectConfig& config) {
    const Clip& clip = *entry.clip;
    if (!clip.clock_text.empty()) return clip.clock_text;

    std::optional<int> base_seconds;
    std::string filename = to_lower(to_utf8(to_path(clip.source).filename()));
    if (auto found = config.start_clocks.find(filename); found != config.start_clocks.end()) {
        base_seconds = found->second;
    } else if (entry.source_clock_seconds) {
        base_seconds = *entry.source_clock_seconds;
    }

    if (!base_seconds) return {};
    int clock_seconds = (*base_seconds + int(clip.start)) % 86400;
    if (clock_seconds < 0) clock_seconds += 86400;
    return std::format("{:02}:{:02}", (clock_seconds / 3600) % 24, (clock_seconds / 60) % 60);
}

export Result<std::size_t> write_subtitles(const std::vector<TimelineEntry>& timeline,
                                           const ScriptDocument& document,
                                           const ProjectConfig& config,
                                           const EngineDefaults& defaults,
                                           int play_width,
                                           int play_height,
                                           const std::filesystem::path& ass_path,
                                           const std::filesystem::path& srt_path) {
    bool portrait = play_height > play_width;
    std::unordered_map<std::string, const TimelineEntry*> timeline_by_id;
    for (const auto& entry : timeline) {
        timeline_by_id[entry.clip->id] = &entry;
    }

    int sub_default_size = portrait ? defaults.sub_size_portrait : defaults.sub_size_landscape;
    int clk_default_size = portrait ? defaults.clock_size_portrait : defaults.clock_size_landscape;
    int card_default_size = portrait ? defaults.card_size_portrait : defaults.card_size_landscape;
    int note_default_size = defaults.note_size;
    const std::string& font = defaults.font_name;

    std::ostringstream ass;
    ass << "[Script Info]\nScriptType: v4.00+\nPlayResX: " << play_width << "\nPlayResY: " << play_height
        << "\nWrapStyle: 0\nScaledBorderAndShadow: yes\n\n[V4+ Styles]\n"
        << "Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\n"
        << "Style: Sub," << font << "," << sub_default_size << ",&H00FFFFFF,&H00FFFFFF,&H000A0A0A,&H80000000,-1,0,0,0,100,100,0,0,1,3.8,1.2,2,"
        << (portrait ? 64 : 90) << "," << (portrait ? 160 : 90) << "," << (portrait ? 360 : 48) << ",1\n"
        << "Style: Note," << font << "," << note_default_size << ",&H00D9ECF2,&H00D9ECF2,&H00101010,&H80000000,0,0,0,0,100,100,0,0,1,3.0,1.0,5,60,60,60,1\n"
        << "Style: NBox," << font << "," << note_default_size << ",&H00D9ECF2,&H00D9ECF2,&H90101215,&H90101215,0,0,0,0,100,100,0,0,3,12,0,5,60,60,60,1\n"
        << "Style: Clk," << font << "," << clk_default_size << ",&H38FFFFFF,&H00FFFFFF,&H00101010,&H80000000,-1,0,0,0,100,100,1,0,1,2.2,0.8,9,60,"
        << (portrait ? 120 : 70) << "," << (portrait ? 140 : 54) << ",1\n"
        << "Style: Card," << font << "," << card_default_size << ",&H00FFFFFF,&H00FFFFFF,&H000A0A0A,&H80000000,-1,0,0,0,100,100,0,0,1,2.0,1.5,5,80,80,80,1\n\n"
        << "[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n";

    std::vector<std::pair<double, std::string>> events;
    std::vector<std::tuple<double, double, std::string>> srt_entries;

    for (const auto& entry : timeline) {
        const Clip& clip = *entry.clip;
        if (clip.kind == ClipKind::Card && (!clip.title.empty() || !clip.subtitle.empty())) {
            std::string body = escape_ass(clip.title);
            if (!clip.subtitle.empty()) {
                body += std::format("\\N{{\\fs{}\\b0\\c&H0098E0FF&}}{}",
                                    std::max(16, int(std::lround(card_default_size * 0.53))),
                                    escape_ass(clip.subtitle));
            }
            double event_start = entry.start + 0.15;
            double event_end = std::max(entry.start + 0.4, entry.end - 0.15);
            events.emplace_back(
                event_start,
                std::format("Dialogue: 5,{},{},Card,CARD,0,0,0,,{{\\an5\\pos({},{})\\fad(300,300)}}{}",
                            format_ass_time(event_start), format_ass_time(event_end),
                            play_width / 2, play_height / 2, body));
        }

        if (clip.show_clock && entry.duration >= 0.6) {
            std::string label = resolve_clock_label(entry, config);
            if (!label.empty()) {
                double event_start = entry.start + 0.2;
                double event_end = std::min(entry.end - 0.1, event_start + std::max(0.2, defaults.clock_duration));
                events.emplace_back(
                    event_start,
                    std::format("Dialogue: 5,{},{},Clk,CLK,0,0,0,,{{\\fad(300,350)}}{}",
                                format_ass_time(event_start), format_ass_time(event_end), escape_ass(label)));
            }
        }
    }

    struct PlacedSubtitle {
        const SubtitleEntry* subtitle = nullptr;
        double start = 0.0;
        double end = 0.0;
    };

    std::vector<PlacedSubtitle> placed;
    for (const auto& subtitle : document.subtitles) {
        auto found = timeline_by_id.find(subtitle.clip_id);
        if (found == timeline_by_id.end()) continue;
        const TimelineEntry& entry = *found->second;
        double start = entry.start + std::max(0.0, subtitle.start);
        double end = std::min(entry.end, entry.start + (subtitle.end > 0.0 ? subtitle.end : entry.duration));
        if (end - start >= 0.25) placed.push_back({&subtitle, start, end});
    }

    std::ranges::sort(placed, [](const PlacedSubtitle& a, const PlacedSubtitle& b) {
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
        const SubtitleEntry& subtitle = *item.subtitle;
        int font_size = subtitle.font_size > 0 ? subtitle.font_size : sub_default_size;
        int sec_size = std::max(22, int(font_size * 0.74));
        int block_height = estimate_lines(subtitle.primary_text, font_size) * int(std::lround(font_size * 1.25));
        if (!subtitle.secondary_text.empty()) {
            block_height += estimate_lines(subtitle.secondary_text, sec_size) * int(std::lround(sec_size * 1.25));
        }
        block_height = std::max(min_slot_step, block_height + 24);

        int slot = subtitle.slot;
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
        if (!subtitle.color.empty()) {
            color = subtitle.color;
        } else if (auto found = document.speakers.find(subtitle.speaker); found != document.speakers.end()) {
            color = found->second;
        }

        int y_offset = 0;
        for (int s = 0; s < slot; ++s) {
            bool active_below = (std::size_t(s) < slot_ends.size() && slot_ends[std::size_t(s)] > item.start + 0.04);
            y_offset += active_below ? slot_heights[std::size_t(s)] : min_slot_step;
        }
        double default_y = portrait ? defaults.sub_y_portrait : defaults.sub_y_landscape;
        double y_percent = subtitle.y_percent > 0.0 ? subtitle.y_percent : default_y;
        int y_position = std::clamp(
            int(std::lround(play_height * y_percent / 100.0)) - y_offset,
            80, play_height - 30);
        int x_position = int(play_width * (portrait ? 0.46 : 0.5));

        std::string body = escape_ass(subtitle.primary_text);
        if (!subtitle.secondary_text.empty()) {
            body += std::format("\\N{{\\fs{}\\b0\\i{}\\c&H00F2F2F2&}}{}",
                                std::max(22, int(font_size * 0.74)),
                                subtitle.italic ? 1 : 0,
                                escape_ass(subtitle.secondary_text));
        }

        events.emplace_back(
            item.start,
            std::format("Dialogue: 2,{},{},Sub,{},0,0,0,,{{\\an2\\pos({},{})\\fs{}\\b{}\\i{}\\c{}&\\fad(70,70)}}{}",
                        format_ass_time(item.start), format_ass_time(item.end), subtitle.speaker,
                        x_position, y_position, font_size,
                        subtitle.bold ? 1 : 0, subtitle.italic ? 1 : 0,
                        hex_to_ass_bgr(color), body));

        std::string srt_text = subtitle.primary_text;
        if (!subtitle.secondary_text.empty()) srt_text += "\n" + subtitle.secondary_text;
        srt_entries.emplace_back(item.start, item.end, std::move(srt_text));
    }

    for (const auto& note : document.notes) {
        auto found = timeline_by_id.find(note.clip_id);
        if (found == timeline_by_id.end()) continue;
        const TimelineEntry& entry = *found->second;
        double start = entry.start + std::max(0.0, note.start);
        double end = std::min(entry.end, entry.start + (note.end > 0.0 ? note.end : entry.duration));
        if (end - start < 0.2) continue;

        std::string body = escape_ass(note.primary_text);
        if (!note.secondary_text.empty()) {
            body += std::format("\\N{{\\fs{}\\b0\\i1\\c&H00E8E8E8&}}{}",
                                std::max(20, int(note.font_size * 0.78)),
                                escape_ass(note.secondary_text));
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
    for (const auto& [_, line] : events) ass << line << "\n";

    if (auto status = write_text(ass_path, ass.str(), true); !status) {
        return fail(std::move(status.error()));
    }

    if (!srt_path.empty()) {
        std::ostringstream srt;
        for (std::size_t i = 0; i < srt_entries.size(); ++i) {
            const auto& [start, end, text] = srt_entries[i];
            srt << (i + 1) << "\n"
                << format_srt_time(start) << " --> " << format_srt_time(end) << "\n"
                << text << "\n\n";
        }
        if (auto status = write_text(srt_path, srt.str(), false); !status) {
            return fail(std::move(status.error()));
        }
    }

    return events.size();
}