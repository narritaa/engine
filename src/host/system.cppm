export module host.system;

import std;
import core.text;
export import host.platform;

static std::mutex key_table_mutex;
static std::unordered_map<std::string, std::mutex> key_locks;
static std::atomic<std::uint64_t> temp_counter{0};

static std::string tail_lines(std::string_view text, std::size_t max_lines = 3) {
    std::vector<std::string> lines;
    for_each_line(text, [&](int, std::string_view raw) {
        std::string line = trim(raw);
        if (!line.empty()) lines.push_back(std::move(line));
        return true;
    });
    std::string out;
    std::size_t start = lines.size() > max_lines ? lines.size() - max_lines : 0;
    for (std::size_t i = start; i < lines.size(); ++i) {
        if (!out.empty()) out.push_back('\n');
        out += "  " + lines[i];
    }
    return out;
}

static std::string format_command_failure(std::string_view label, int code, std::string_view detail) {
    std::string tail = tail_lines(detail);
    return tail.empty()
        ? std::format("{} failed (exit {})", label, code)
        : std::format("{} failed (exit {})\n{}", label, code, tail);
}

export std::string to_slash(const std::filesystem::path& value) {
    std::string text = filesystem::utf8(value);
    std::ranges::replace(text, '\\', '/');
    return text;
}

export std::filesystem::path temp_path(const std::filesystem::path& target, std::string_view suffix = ".tmp") {
    auto seq = temp_counter.fetch_add(1, std::memory_order_relaxed);
    auto out = target;
    out += std::format(".{}.{}{}", process::id(), seq, suffix);
    return out;
}

export result<std::vector<std::uint8_t>> read_bytes(const std::filesystem::path& value) {
    std::ifstream stream(value, std::ios::binary | std::ios::ate);
    if (!stream) return fail("Open failed: {}", filesystem::utf8(value));
    std::streampos end = stream.tellg();
    if (end < 0) return fail("Read failed: {}", filesystem::utf8(value));

    std::vector<std::uint8_t> content(static_cast<std::size_t>(end));
    stream.seekg(0, std::ios::beg);
    if (!content.empty() && !stream.read(reinterpret_cast<char*>(content.data()), std::streamsize(content.size()))) {
        return fail("Read failed: {}", filesystem::utf8(value));
    }
    return content;
}

export status write_bytes(const std::filesystem::path& value, std::span<const std::uint8_t> content) {
    std::error_code error;
    if (value.has_parent_path()) std::filesystem::create_directories(value.parent_path(), error);

    auto staging = temp_path(value);
    {
        std::ofstream stream(staging, std::ios::binary | std::ios::trunc);
        if (!stream) return fail("Write failed: {}", filesystem::utf8(value));
        if (!content.empty()) {
            stream.write(reinterpret_cast<const char*>(content.data()), std::streamsize(content.size()));
        }
        stream.flush();
        if (!stream.good()) {
            stream.close();
            std::filesystem::remove(staging, error);
            return fail("Flush failed: {}", filesystem::utf8(value));
        }
    }
    return filesystem::replace(staging, value);
}

export result<std::string> read_text(const std::filesystem::path& value) {
    auto bytes = read_bytes(value);
    if (!bytes) return fail(std::move(bytes.error()));

    std::size_t skip = (bytes->size() >= 3 && (*bytes)[0] == 0xEF && (*bytes)[1] == 0xBB && (*bytes)[2] == 0xBF) ? 3 : 0;
    return std::string(reinterpret_cast<const char*>(bytes->data() + skip), bytes->size() - skip);
}

export status write_text(const std::filesystem::path& value, std::string_view content, bool write_bom = false) {
    if (!write_bom) {
        return write_bytes(value, std::span<const std::uint8_t>(
            reinterpret_cast<const std::uint8_t*>(content.data()), content.size()));
    }
    std::vector<std::uint8_t> buf;
    buf.reserve(content.size() + 3);
    buf.push_back(0xEF);
    buf.push_back(0xBB);
    buf.push_back(0xBF);
    const auto* ptr = reinterpret_cast<const std::uint8_t*>(content.data());
    buf.insert(buf.end(), ptr, ptr + content.size());
    return write_bytes(value, buf);
}

export bool valid_file(const std::filesystem::path& value, std::uintmax_t minimum_bytes = 1000) {
    std::error_code error;
    return std::filesystem::is_regular_file(value, error) &&
           std::filesystem::file_size(value, error) >= minimum_bytes;
}

export std::string file_fingerprint(const std::filesystem::path& value) {
    std::error_code error;
    if (!std::filesystem::is_regular_file(value, error)) return "0:0";
    auto size = std::filesystem::file_size(value, error);
    if (error) size = 0;
    error.clear();
    auto mtime = std::filesystem::last_write_time(value, error);
    long long ticks = error ? 0LL : static_cast<long long>(mtime.time_since_epoch().count());
    return std::format("{}:{}", size, ticks);
}

export std::mutex& lock_for_key(const std::string& key) {
    std::lock_guard lock(key_table_mutex);
    return key_locks.try_emplace(key).first->second;
}

export status run_checked(const std::vector<std::string>& arguments,
                          const std::filesystem::path& working_directory = {},
                          std::string_view tag = {}) {
    auto res = process::run(arguments, working_directory, true, process::capture_mode::text, false);
    if (!res) return fail(std::move(res.error()));
    if (res->exit_code != 0) {
        std::string_view label = tag.empty()
            ? (arguments.empty() ? std::string_view("command") : std::string_view(arguments[0]))
            : tag;
        return fail(format_command_failure(label, res->exit_code, res->text));
    }
    return {};
}

export result<std::string> capture_text(const std::vector<std::string>& arguments) {
    auto res = process::run(arguments, {}, false, process::capture_mode::text, true);
    if (!res) return fail(std::move(res.error()));
    if (res->exit_code != 0) {
        return fail(format_command_failure(arguments.empty() ? "command" : arguments[0], res->exit_code, res->error_text));
    }
    return std::move(res->text);
}

export result<std::vector<std::uint8_t>> capture_bytes(const std::vector<std::string>& arguments) {
    auto res = process::run(arguments, {}, false, process::capture_mode::binary, true);
    if (!res) return fail(std::move(res.error()));
    if (res->exit_code != 0) {
        return fail(format_command_failure(arguments.empty() ? "command" : arguments[0], res->exit_code, res->error_text));
    }
    return std::move(res->bytes);
}

export status ensure_package(std::string_view name,
                             std::initializer_list<std::string_view> required_commands,
                             bool auto_install = false) {
    std::vector<std::string> missing;
    for (std::string_view cmd : required_commands) {
        if (!process::exists(cmd)) missing.emplace_back(cmd);
    }
    if (missing.empty()) return {};

    std::string missing_list;
    for (std::size_t i = 0; i < missing.size(); ++i) {
        if (i > 0) missing_list += ", ";
        missing_list += missing[i];
    }

    auto found = package::find(name);
    if (!found) return fail("Missing {} (install '{}' and add to PATH)", missing_list, name);

    std::string cmd_line;
    for (std::size_t i = 0; i < found->command.size(); ++i) {
        if (i > 0) cmd_line.push_back(' ');
        cmd_line += found->command[i];
    }

    if (!auto_install) {
        if (!terminal::interactive(terminal::stream::input) ||
            !terminal::interactive(terminal::stream::error)) {
            return fail("Missing {} -> run: {}", missing_list, cmd_line);
        }
        emit(diag_level::warn, "Missing: {}", missing_list);
        std::cerr << "[Setup] Install " << name << " via " << found->manager << "? [Y/n] " << std::flush;
        std::string answer;
        if (!std::getline(std::cin, answer)) return fail("Missing {}", missing_list);
        answer = to_lower(trim(answer));
        if (!answer.empty() && answer != "y" && answer != "yes") {
            return fail("Missing {} (run: {})", missing_list, cmd_line);
        }
    }

    emit(diag_level::info, "Installing {} via {}...", name, found->manager);
    auto exit_code = terminal::run(found->command);
    if (!exit_code) return fail(std::move(exit_code.error()));
    if (*exit_code != 0) return fail("Install '{}' failed (exit {})", name, *exit_code);

    process::reload_path();
    for (std::string_view cmd : required_commands) {
        if (!process::exists(cmd)) {
            emit(diag_level::ok, "Installed. Reopen terminal to refresh PATH.");
            return fail("PATH reload required");
        }
    }

    emit(diag_level::ok, "{} ready", name);
    return {};
}

export status ensure_ffmpeg(bool auto_install = false) {
    return ensure_package("ffmpeg", {"ffmpeg", "ffprobe"}, auto_install);
}

export template <class Task>
status parallel_for(std::size_t count, int worker_count, Task&& task) {
    if (count == 0) return {};

    std::atomic<std::size_t> next_index{0};
    std::atomic<bool> failed{false};
    std::mutex error_mutex;
    std::string first_error;

    auto record_error = [&](std::string message) {
        failed.store(true, std::memory_order_release);
        std::lock_guard lock(error_mutex);
        if (first_error.empty()) first_error = std::move(message);
    };

    int thread_count = std::clamp(worker_count, 1, int(std::min<std::size_t>(count, 64)));
    {
        std::vector<std::jthread> pool;
        pool.reserve(std::size_t(thread_count));
        for (int worker = 0; worker < thread_count; ++worker) {
            pool.emplace_back([&]() {
                while (!failed.load(std::memory_order_acquire)) {
                    std::size_t index = next_index.fetch_add(1, std::memory_order_relaxed);
                    if (index >= count) break;
                    try {
                        status st = task(index);
                        if (!st) record_error(std::move(st.error()));
                    } catch (const std::exception& ex) {
                        record_error(ex.what());
                    } catch (...) {
                        record_error("Unknown exception in worker thread");
                    }
                }
            });
        }
    }

    if (failed.load(std::memory_order_acquire)) return fail(std::move(first_error));
    return {};
}
