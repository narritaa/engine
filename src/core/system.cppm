module;

#include <stdlib.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>

export module core.system;

import std;
import core.text;

std::mutex spawn_mutex;
std::mutex key_table_mutex;
std::unordered_map<std::string, std::shared_ptr<std::mutex>> key_locks;

std::string quote_argument(std::string_view text) {
    if (text.empty()) return "\"\"";
    if (text.find_first_of(" \t\"&|();,='[]") == std::string_view::npos) {
        return std::string(text);
    }

    std::string output = "\"";
    std::size_t backslashes = 0;
    for (char character : text) {
        if (character == '\\') {
            ++backslashes;
        } else if (character == '"') {
            output.append(backslashes * 2 + 1, '\\');
            output.push_back('"');
            backslashes = 0;
        } else {
            output.append(backslashes, '\\');
            backslashes = 0;
            output.push_back(character);
        }
    }
    output.append(backslashes * 2, '\\');
    output.push_back('"');
    return output;
}

export void initialize_console() {
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
}

export std::wstring to_wide(std::string_view text) {
    if (text.empty()) return {};
    int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0);
    if (length <= 0) return {};
    std::wstring output(std::size_t(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), output.data(), length);
    return output;
}

export std::string to_utf8(std::wstring_view text) {
    if (text.empty()) return {};
    int length = WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0, nullptr, nullptr);
    if (length <= 0) return {};
    std::string output(std::size_t(length), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), output.data(), length, nullptr, nullptr);
    return output;
}

export std::filesystem::path to_path(std::string_view text) {
    return std::filesystem::path(to_wide(text));
}

export std::string to_utf8(const std::filesystem::path& path) {
    return to_utf8(std::wstring_view(path.native()));
}

export std::string to_posix(const std::filesystem::path& path) {
    std::string text = to_utf8(path);
    std::ranges::replace(text, '\\', '/');
    return text;
}

export std::vector<std::string> command_arguments(int count, char** values) {
    int wide_count = 0;
    LPWSTR* wide_values = CommandLineToArgvW(GetCommandLineW(), &wide_count);
    if (wide_values && wide_count > 0) {
        std::vector<std::string> output;
        output.reserve(std::size_t(wide_count));
        for (int index = 0; index < wide_count; ++index) {
            output.push_back(to_utf8(std::wstring_view(wide_values[index])));
        }
        LocalFree(wide_values);
        return output;
    }

    std::vector<std::string> output;
    output.reserve(std::size_t(std::max(0, count)));
    for (int index = 0; index < count; ++index) {
        output.emplace_back(values[index]);
    }
    return output;
}

export std::filesystem::path executable_directory() {
    std::wstring buffer(32768, L'\0');
    DWORD length = GetModuleFileNameW(nullptr, buffer.data(), DWORD(buffer.size()));
    std::error_code error;
    if (length > 0 && length < buffer.size()) {
        buffer.resize(length);
        auto canonical = std::filesystem::weakly_canonical(std::filesystem::path(buffer), error);
        if (!error && canonical.has_parent_path()) return canonical.parent_path();
    }
    auto current = std::filesystem::current_path(error);
    return error ? std::filesystem::path{} : current;
}

export Result<std::string> read_text(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) return fail("Open failed: " + to_utf8(path));

    std::string content((std::istreambuf_iterator<char>(stream)), {});
    if (stream.bad()) return fail("Read failed: " + to_utf8(path));

    if (content.size() >= 3 &&
        static_cast<std::uint8_t>(content[0]) == 0xEF &&
        static_cast<std::uint8_t>(content[1]) == 0xBB &&
        static_cast<std::uint8_t>(content[2]) == 0xBF) {
        content.erase(0, 3);
    }
    return content;
}

export Status replace_file(const std::filesystem::path& source, const std::filesystem::path& target) {
    std::error_code error;
    if (target.has_parent_path()) std::filesystem::create_directories(target.parent_path(), error);
    if (MoveFileExW(source.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED)) {
        return {};
    }
    std::filesystem::copy_file(source, target, std::filesystem::copy_options::overwrite_existing, error);
    if (error) return fail(std::format("Replace failed: {} ({})", to_utf8(target), error.message()));
    std::filesystem::remove(source, error);
    return {};
}

export Status write_text(const std::filesystem::path& path, std::string_view content, bool write_bom = false) {
    std::error_code error;
    if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), error);

    auto temp_path = path;
    temp_path += ".tmp";
    {
        std::ofstream stream(temp_path, std::ios::binary | std::ios::trunc);
        if (!stream) return fail("Write failed: " + to_utf8(path));
        if (write_bom) stream.write("\xEF\xBB\xBF", 3);
        stream.write(content.data(), std::streamsize(content.size()));
        stream.flush();
        if (!stream.good()) {
            stream.close();
            std::filesystem::remove(temp_path, error);
            return fail("Flush failed: " + to_utf8(path));
        }
    }
    return replace_file(temp_path, path);
}

export bool is_valid_file(const std::filesystem::path& path, std::uintmax_t minimum_bytes = 1000) {
    std::error_code error;
    return std::filesystem::is_regular_file(path, error) &&
           std::filesystem::file_size(path, error) >= minimum_bytes;
}

export std::string file_fingerprint(const std::filesystem::path& path) {
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error)) return "0:0";
    auto size = std::filesystem::file_size(path, error);
    if (error) size = 0;
    error.clear();
    auto mtime = std::filesystem::last_write_time(path, error);
    long long ticks = error ? 0LL : static_cast<long long>(mtime.time_since_epoch().count());
    return std::format("{}:{}", size, ticks);
}

export std::shared_ptr<std::mutex> lock_for_key(const std::string& key) {
    std::lock_guard lock(key_table_mutex);
    auto& entry = key_locks[key];
    if (!entry) entry = std::make_unique<std::mutex>();
    return entry;
}

export Result<int> run_process(const std::vector<std::string>& arguments,
                               const std::filesystem::path& working_directory,
                               bool merge_error,
                               std::string* text_output,
                               std::vector<std::uint8_t>* binary_output,
                               std::string* error_output = nullptr) {
    if (arguments.empty()) return fail("Empty process command");

    std::string command;
    for (std::size_t index = 0; index < arguments.size(); ++index) {
        if (index > 0) command.push_back(' ');
        command += quote_argument(arguments[index]);
    }

    std::wstring command_wide = to_wide(command);
    std::wstring directory_wide = working_directory.wstring();
    std::vector<wchar_t> command_buffer(command_wide.begin(), command_wide.end());
    command_buffer.push_back(L'\0');

    HANDLE read_pipe = nullptr;
    HANDLE err_read_pipe = nullptr;
    PROCESS_INFORMATION process_info{};
    DWORD spawn_error = 0;

    {
        // Serialize inheritable pipe creation and CreateProcessW across worker threads.
        std::lock_guard lock(spawn_mutex);
        SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
        HANDLE write_pipe = nullptr;
        if (!CreatePipe(&read_pipe, &write_pipe, &security, 1 << 20)) {
            return fail(std::format("CreatePipe failed: {}", GetLastError()));
        }
        SetHandleInformation(read_pipe, HANDLE_FLAG_INHERIT, 0);

        HANDLE err_write_pipe = nullptr;
        if (!merge_error && error_output) {
            if (!CreatePipe(&err_read_pipe, &err_write_pipe, &security, 65536)) {
                DWORD err = GetLastError();
                CloseHandle(read_pipe);
                CloseHandle(write_pipe);
                return fail(std::format("CreatePipe(stderr) failed: {}", err));
            }
            SetHandleInformation(err_read_pipe, HANDLE_FLAG_INHERIT, 0);
        }

        HANDLE null_input = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                        &security, OPEN_EXISTING, 0, nullptr);
        HANDLE null_error = (merge_error || err_write_pipe)
            ? INVALID_HANDLE_VALUE
            : CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                          &security, OPEN_EXISTING, 0, nullptr);

        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        startup.dwFlags = STARTF_USESTDHANDLES;
        startup.hStdInput = null_input;
        startup.hStdOutput = write_pipe;
        startup.hStdError = merge_error ? write_pipe : (err_write_pipe ? err_write_pipe : null_error);

        BOOL started = CreateProcessW(
            nullptr, command_buffer.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
            nullptr, directory_wide.empty() ? nullptr : directory_wide.c_str(),
            &startup, &process_info);
        if (!started) spawn_error = GetLastError();

        CloseHandle(write_pipe);
        if (err_write_pipe) CloseHandle(err_write_pipe);
        if (null_input != INVALID_HANDLE_VALUE) CloseHandle(null_input);
        if (null_error != INVALID_HANDLE_VALUE) CloseHandle(null_error);
        if (!started) {
            CloseHandle(read_pipe);
            if (err_read_pipe) CloseHandle(err_read_pipe);
            if (spawn_error == ERROR_FILE_NOT_FOUND) {
                return fail(std::format("'{}' not found in PATH (ensure FFmpeg/ffprobe is installed and in PATH)", arguments[0]));
            }
            return fail(std::format("CreateProcessW failed for '{}' (error {})", arguments[0], spawn_error));
        }
    }

    std::optional<std::jthread> err_reader;
    if (err_read_pipe) {
        err_reader.emplace([err_read_pipe, error_output]() {
            char err_buf[8192];
            DWORD err_bytes = 0;
            while (ReadFile(err_read_pipe, err_buf, sizeof(err_buf), &err_bytes, nullptr) && err_bytes > 0) {
                error_output->append(err_buf, err_bytes);
                if (error_output->size() > 65536) {
                    error_output->erase(0, error_output->size() - 32768);
                }
            }
            CloseHandle(err_read_pipe);
        });
    }

    std::uint8_t buffer[65536];
    DWORD bytes_read = 0;
    while (ReadFile(read_pipe, buffer, sizeof(buffer), &bytes_read, nullptr) && bytes_read > 0) {
        if (binary_output) {
            binary_output->insert(binary_output->end(), buffer, buffer + bytes_read);
        } else if (text_output) {
            text_output->append(reinterpret_cast<const char*>(buffer), bytes_read);
            if (merge_error && text_output->size() > 65536) {
                text_output->erase(0, text_output->size() - 32768);
            }
        }
    }

    CloseHandle(read_pipe);
    err_reader.reset();
    WaitForSingleObject(process_info.hProcess, INFINITE);
    DWORD exit_code = 1;
    GetExitCodeProcess(process_info.hProcess, &exit_code);
    CloseHandle(process_info.hThread);
    CloseHandle(process_info.hProcess);
    return int(exit_code);
}

export Status run_checked(const std::vector<std::string>& arguments,
                          const std::filesystem::path& working_directory = {},
                          std::string_view tag = {}) {
    std::string output;
    auto code = run_process(arguments, working_directory, true, &output, nullptr);
    if (!code) return fail(std::move(code.error()));
    if (*code != 0) {
        std::string_view tail = output.size() > 1200
            ? std::string_view(output).substr(output.size() - 1200)
            : std::string_view(output);
        return fail(std::format("Command failed [{}] exit={}\n{}", tag, *code, tail));
    }
    return {};
}

export Result<std::string> capture_text(const std::vector<std::string>& arguments) {
    std::string output;
    std::string err_output;
    auto code = run_process(arguments, {}, false, &output, nullptr, &err_output);
    if (!code) return fail(std::move(code.error()));
    if (*code != 0) {
        std::string trimmed_err = trim(err_output);
        if (trimmed_err.size() > 1200) trimmed_err = trimmed_err.substr(trimmed_err.size() - 1200);
        if (!trimmed_err.empty()) {
            return fail(std::format("Command failed '{}' (exit {})\n{}",
                                    arguments.empty() ? "" : arguments[0], *code, trimmed_err));
        }
        return fail(std::format("Command failed '{}' (exit {})", arguments.empty() ? "" : arguments[0], *code));
    }
    return output;
}

export Result<std::vector<std::uint8_t>> capture_bytes(const std::vector<std::string>& arguments) {
    std::vector<std::uint8_t> output;
    std::string err_output;
    auto code = run_process(arguments, {}, false, nullptr, &output, &err_output);
    if (!code) return fail(std::move(code.error()));
    if (*code != 0) {
        std::string trimmed_err = trim(err_output);
        if (trimmed_err.size() > 1200) trimmed_err = trimmed_err.substr(trimmed_err.size() - 1200);
        if (!trimmed_err.empty()) {
            return fail(std::format("Command failed '{}' (exit {})\n{}",
                                    arguments.empty() ? "" : arguments[0], *code, trimmed_err));
        }
        return fail(std::format("Command failed '{}' (exit {})", arguments.empty() ? "" : arguments[0], *code));
    }
    return output;
}

export template <class Task>
Status parallel_for(std::size_t count, int worker_count, Task&& task) {
    if (count == 0) return {};

    std::atomic<std::size_t> next_index{0};
    std::atomic<bool> failed{false};
    std::mutex error_mutex;
    std::string first_error;

    int thread_count = std::clamp(worker_count, 1, int(std::min<std::size_t>(count, 64)));
    {
        std::vector<std::jthread> pool;
        pool.reserve(std::size_t(thread_count));
        for (int worker = 0; worker < thread_count; ++worker) {
            pool.emplace_back([&]() {
                while (!failed.load(std::memory_order_acquire)) {
                    std::size_t index = next_index.fetch_add(1, std::memory_order_relaxed);
                    if (index >= count) break;
                    Status status = task(index);
                    if (!status) {
                        failed.store(true, std::memory_order_release);
                        std::lock_guard lock(error_mutex);
                        if (first_error.empty()) first_error = std::move(status.error());
                    }
                }
            });
        }
    }

    if (failed.load(std::memory_order_acquire)) return fail(std::move(first_error));
    return {};
}