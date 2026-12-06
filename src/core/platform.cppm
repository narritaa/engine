module;

#if defined(_WIN32)
    #include <stdlib.h>
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #include <windows.h>
    #include <winreg.h>
    #include <shellapi.h>
    #include <mmsystem.h>
    #ifndef ENABLE_VIRTUAL_TERMINAL_PROCESSING
        #define ENABLE_VIRTUAL_TERMINAL_PROCESSING 0x0004
    #endif
#else
    #include <errno.h>
    #include <fcntl.h>
    #include <stdlib.h>
    #include <string.h>
    #include <sys/wait.h>
    #include <unistd.h>
    #if defined(__APPLE__)
        #include <mach-o/dyld.h>
    #endif
#endif

export module core.platform;

import std;
import core.text;

// --- Internal OS helpers ---

std::mutex spawn_mutex;

#if defined(_WIN32)
std::wstring utf8_to_wide(std::string_view text) {
    if (text.empty()) return {};
    int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0);
    if (length <= 0) return {};
    std::wstring out(std::size_t(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), out.data(), length);
    return out;
}

std::string wide_to_utf8(std::wstring_view text) {
    if (text.empty()) return {};
    int length = WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0, nullptr, nullptr);
    if (length <= 0) return {};
    std::string out(std::size_t(length), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), out.data(), length, nullptr, nullptr);
    return out;
}

std::string quote_win32_arg(std::string_view text) {
    if (text.empty()) return "\"\"";
    if (text.find_first_of(" \t\"&|();,='[]") == std::string_view::npos) {
        return std::string(text);
    }

    std::string out = "\"";
    std::size_t backslashes = 0;
    for (char ch : text) {
        if (ch == '\\') {
            ++backslashes;
        } else if (ch == '"') {
            out.append(backslashes * 2 + 1, '\\');
            out.push_back('"');
            backslashes = 0;
        } else {
            out.append(backslashes, '\\');
            backslashes = 0;
            out.push_back(ch);
        }
    }
    out.append(backslashes * 2, '\\');
    out.push_back('"');
    return out;
}

std::vector<wchar_t> build_win32_cmdline(const std::vector<std::string>& arguments) {
    std::string joined;
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        if (i > 0) joined.push_back(' ');
        joined += quote_win32_arg(arguments[i]);
    }
    std::wstring wide = utf8_to_wide(joined);
    std::vector<wchar_t> buffer(wide.begin(), wide.end());
    buffer.push_back(L'\0');
    return buffer;
}
#else
bool create_cloexec_pipe(int fds[2]) noexcept {
    if (pipe(fds) != 0) return false;
    if (fcntl(fds[0], F_SETFD, FD_CLOEXEC) != 0 || fcntl(fds[1], F_SETFD, FD_CLOEXEC) != 0) {
        close(fds[0]);
        close(fds[1]);
        return false;
    }
    return true;
}

void redirect_fd(int from_fd, int target_fd) noexcept {
    if (from_fd == target_fd) {
        int flags = fcntl(target_fd, F_GETFD);
        if (flags >= 0) fcntl(target_fd, F_SETFD, flags & ~FD_CLOEXEC);
    } else {
        dup2(from_fd, target_fd);
    }
}
#endif

// --- Top-level platform utilities ---

export struct timer {
    unsigned period_ms = 1;

    explicit timer(unsigned ms = 1) noexcept;
    ~timer() noexcept;
    timer(const timer&) = delete;
    timer& operator=(const timer&) = delete;
    timer(timer&&) = delete;
    timer& operator=(timer&&) = delete;
};

timer::timer(unsigned ms) noexcept : period_ms(ms) {
#if defined(_WIN32)
    timeBeginPeriod(period_ms);
#endif
}

timer::~timer() noexcept {
#if defined(_WIN32)
    timeEndPeriod(period_ms);
#endif
}

export constexpr std::string_view default_font() noexcept {
#if defined(_WIN32)
    return "Segoe UI";
#elif defined(__APPLE__)
    return "Helvetica Neue";
#else
    return "DejaVu Sans";
#endif
}

// --- Filesystem ---

export namespace filesystem {

std::filesystem::path path(std::string_view text) {
#if defined(_WIN32)
    return std::filesystem::path(utf8_to_wide(text));
#else
    return std::filesystem::path(std::string(text));
#endif
}

std::string utf8(const std::filesystem::path& value) {
#if defined(_WIN32)
    return wide_to_utf8(std::wstring_view(value.native()));
#else
    return value.native();
#endif
}

status replace(const std::filesystem::path& source, const std::filesystem::path& target) {
    std::error_code error;
    if (target.has_parent_path()) std::filesystem::create_directories(target.parent_path(), error);
#if defined(_WIN32)
    if (MoveFileExW(source.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED)) {
        return {};
    }
#else
    error.clear();
    std::filesystem::rename(source, target, error);
    if (!error) return {};
#endif
    error.clear();
    std::filesystem::copy_file(source, target, std::filesystem::copy_options::overwrite_existing, error);
    if (error) return fail("Replace failed: {} ({})", utf8(target), error.message());
    std::filesystem::remove(source, error);
    return {};
}

} // namespace filesystem

// --- Clock ---

export namespace wall_clock {

std::optional<std::chrono::seconds> local(std::int64_t epoch) {
#if defined(_WIN32)
    constexpr std::int64_t epoch_offset = 11644473600LL;
    if (epoch < -epoch_offset) return std::nullopt;
    std::uint64_t ticks = static_cast<std::uint64_t>(epoch + epoch_offset) * 10000000ULL;
    FILETIME ft{
        static_cast<DWORD>(ticks & 0xFFFFFFFFULL),
        static_cast<DWORD>(ticks >> 32)
    };
    SYSTEMTIME utc_st{};
    SYSTEMTIME loc_st{};
    if (!FileTimeToSystemTime(&ft, &utc_st)) return std::nullopt;
    if (!SystemTimeToTzSpecificLocalTime(nullptr, &utc_st, &loc_st)) return std::nullopt;
    return std::chrono::seconds{loc_st.wHour * 3600 + loc_st.wMinute * 60 + loc_st.wSecond};
#else
    try {
        const auto* zone = std::chrono::current_zone();
        auto loc = zone->to_local(std::chrono::sys_seconds{std::chrono::seconds{epoch}});
        auto day = std::chrono::floor<std::chrono::days>(loc);
        return std::chrono::duration_cast<std::chrono::seconds>(loc - day);
    } catch (...) {
        return std::nullopt;
    }
#endif
}

std::chrono::seconds utc_offset() {
#if defined(_WIN32)
    TIME_ZONE_INFORMATION tzi{};
    DWORD state = GetTimeZoneInformation(&tzi);
    if (state == TIME_ZONE_ID_INVALID) return std::chrono::seconds{0};
    LONG bias = tzi.Bias;
    if (state == TIME_ZONE_ID_STANDARD) bias += tzi.StandardBias;
    else if (state == TIME_ZONE_ID_DAYLIGHT) bias += tzi.DaylightBias;
    return std::chrono::seconds{-static_cast<std::int64_t>(bias) * 60};
#else
    try {
        return std::chrono::current_zone()->get_info(std::chrono::system_clock::now()).offset;
    } catch (...) {
        return std::chrono::seconds{0};
    }
#endif
}

} // namespace wall_clock

// --- Terminal ---

export namespace terminal {

enum class stream {
    input,
    output,
    error
};

void setup() {
#if defined(_WIN32)
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
    for (DWORD handle_id : {STD_OUTPUT_HANDLE, STD_ERROR_HANDLE}) {
        HANDLE handle = GetStdHandle(handle_id);
        DWORD mode = 0;
        if (handle != INVALID_HANDLE_VALUE && handle != nullptr && GetConsoleMode(handle, &mode)) {
            SetConsoleMode(handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
        }
    }
#endif
}

bool interactive(stream target) noexcept {
#if defined(_WIN32)
    DWORD id = (target == stream::input) ? STD_INPUT_HANDLE
             : (target == stream::output) ? STD_OUTPUT_HANDLE
                                          : STD_ERROR_HANDLE;
    HANDLE handle = GetStdHandle(id);
    DWORD mode = 0;
    return handle != INVALID_HANDLE_VALUE && handle != nullptr && GetConsoleMode(handle, &mode) != 0;
#else
    int fd = (target == stream::input) ? STDIN_FILENO
           : (target == stream::output) ? STDOUT_FILENO
                                        : STDERR_FILENO;
    return isatty(fd) != 0;
#endif
}

result<int> run(const std::vector<std::string>& arguments) {
    if (arguments.empty()) return fail("Empty command");
#if defined(_WIN32)
    auto cmdline = build_win32_cmdline(arguments);
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION proc{};
    if (!CreateProcessW(nullptr, cmdline.data(), nullptr, nullptr, FALSE, 0,
                        nullptr, nullptr, &startup, &proc)) {
        return fail("Failed to launch '{}' (error {})", arguments[0], GetLastError());
    }
    WaitForSingleObject(proc.hProcess, INFINITE);
    DWORD exit_code = 1;
    GetExitCodeProcess(proc.hProcess, &exit_code);
    CloseHandle(proc.hThread);
    CloseHandle(proc.hProcess);
    return int(exit_code);
#else
    std::vector<std::string> storage = arguments;
    std::vector<char*> argv;
    argv.reserve(storage.size() + 1);
    for (auto& arg : storage) argv.push_back(arg.data());
    argv.push_back(nullptr);

    pid_t child = fork();
    if (child < 0) return fail("fork failed: {}", std::strerror(errno));
    if (child == 0) {
        execvp(argv[0], argv.data());
        _exit(errno == ENOENT ? 127 : 126);
    }

    int st = 0;
    while (waitpid(child, &st, 0) < 0 && errno == EINTR) {}
    if (WIFEXITED(st)) return WEXITSTATUS(st);
    if (WIFSIGNALED(st)) return 128 + WTERMSIG(st);
    return 1;
#endif
}

} // namespace terminal

// --- Process ---

export namespace process {

std::uint64_t id() noexcept {
#if defined(_WIN32)
    return static_cast<std::uint64_t>(GetCurrentProcessId());
#else
    return static_cast<std::uint64_t>(getpid());
#endif
}

std::vector<std::string> arguments(int argc, char** argv) {
#if defined(_WIN32)
    int wide_count = 0;
    LPWSTR* wide_values = CommandLineToArgvW(GetCommandLineW(), &wide_count);
    if (wide_values && wide_count > 0) {
        std::vector<std::string> out;
        out.reserve(std::size_t(wide_count));
        for (int i = 0; i < wide_count; ++i) {
            out.push_back(wide_to_utf8(std::wstring_view(wide_values[i])));
        }
        LocalFree(wide_values);
        return out;
    }
#endif
    std::vector<std::string> out;
    out.reserve(std::size_t(std::max(0, argc)));
    for (int i = 0; i < argc; ++i) out.emplace_back(argv[i]);
    return out;
}

std::filesystem::path executable() {
    std::error_code error;
#if defined(_WIN32)
    std::wstring buffer(32768, L'\0');
    DWORD length = GetModuleFileNameW(nullptr, buffer.data(), DWORD(buffer.size()));
    if (length > 0 && length < buffer.size()) {
        buffer.resize(length);
        auto canonical = std::filesystem::weakly_canonical(std::filesystem::path(buffer), error);
        if (!error) return canonical;
        return std::filesystem::path(buffer);
    }
#elif defined(__APPLE__)
    std::uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);
    if (size > 0) {
        std::string buffer(size, '\0');
        if (_NSGetExecutablePath(buffer.data(), &size) == 0) {
            auto canonical = std::filesystem::weakly_canonical(std::filesystem::path(buffer.c_str()), error);
            if (!error) return canonical;
            return std::filesystem::path(buffer.c_str());
        }
    }
#elif defined(__linux__)
    auto link = std::filesystem::read_symlink("/proc/self/exe", error);
    if (!error) {
        auto canonical = std::filesystem::weakly_canonical(link, error);
        return error ? link : canonical;
    }
#endif
    auto current = std::filesystem::current_path(error);
    return error ? std::filesystem::path{} : current;
}

bool exists(std::string_view name) {
    if (name.empty()) return false;
#if defined(_WIN32)
    std::wstring wide_name = utf8_to_wide(name);
    if (wide_name.find(L'.') != std::wstring::npos) {
        return SearchPathW(nullptr, wide_name.c_str(), nullptr, 0, nullptr, nullptr) > 0;
    }
    for (const wchar_t* ext : {L".exe", L".cmd", L".bat"}) {
        if (SearchPathW(nullptr, wide_name.c_str(), ext, 0, nullptr, nullptr) > 0) return true;
    }
    return false;
#else
    const char* path_env = std::getenv("PATH");
    if (!path_env) return false;
    std::string_view dirs(path_env);
    std::size_t pos = 0;
    while (pos <= dirs.size()) {
        auto end = dirs.find(':', pos);
        auto dir = (end == std::string_view::npos) ? dirs.substr(pos) : dirs.substr(pos, end - pos);
        if (!dir.empty()) {
            std::string full = std::string(dir) + "/" + std::string(name);
            if (access(full.c_str(), X_OK) == 0) return true;
        }
        if (end == std::string_view::npos) break;
        pos = end + 1;
    }
    return false;
#endif
}

void reload_path() {
#if defined(_WIN32)
    auto read_reg = [](HKEY root, const wchar_t* subkey) -> std::wstring {
        HKEY key = nullptr;
        if (RegOpenKeyExW(root, subkey, 0, KEY_READ, &key) != ERROR_SUCCESS) return {};
        DWORD type = 0;
        DWORD bytes = 0;
        std::wstring value;
        if (RegQueryValueExW(key, L"Path", nullptr, &type, nullptr, &bytes) == ERROR_SUCCESS &&
            (type == REG_SZ || type == REG_EXPAND_SZ) && bytes >= sizeof(wchar_t)) {
            value.resize(bytes / sizeof(wchar_t));
            if (RegQueryValueExW(key, L"Path", nullptr, &type,
                                 reinterpret_cast<BYTE*>(value.data()), &bytes) == ERROR_SUCCESS) {
                while (!value.empty() && value.back() == L'\0') value.pop_back();
                if (type == REG_EXPAND_SZ) {
                    DWORD needed = ExpandEnvironmentStringsW(value.c_str(), nullptr, 0);
                    if (needed > 0) {
                        std::wstring expanded(needed, L'\0');
                        ExpandEnvironmentStringsW(value.c_str(), expanded.data(), needed);
                        while (!expanded.empty() && expanded.back() == L'\0') expanded.pop_back();
                        value = std::move(expanded);
                    }
                }
            } else {
                value.clear();
            }
        }
        RegCloseKey(key);
        return value;
    };

    std::wstring machine = read_reg(
        HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Environment");
    std::wstring user = read_reg(HKEY_CURRENT_USER, L"Environment");

    std::wstring merged = machine;
    if (!user.empty()) {
        if (!merged.empty() && merged.back() != L';') merged.push_back(L';');
        merged += user;
    }
    if (!merged.empty()) SetEnvironmentVariableW(L"PATH", merged.c_str());
#endif
}

result<int> run(const std::vector<std::string>& arguments,
                const std::filesystem::path& working_directory,
                bool merge_error,
                std::string* text_output,
                std::vector<std::uint8_t>* binary_output,
                std::string* error_output = nullptr) {
    if (arguments.empty()) return fail("Empty process command");

#if defined(_WIN32)
    auto cmdline = build_win32_cmdline(arguments);
    std::wstring directory_wide = working_directory.wstring();

    HANDLE read_pipe = nullptr;
    HANDLE err_read_pipe = nullptr;
    PROCESS_INFORMATION proc{};
    DWORD spawn_error = 0;

    {
        std::lock_guard lock(spawn_mutex);
        SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
        HANDLE write_pipe = nullptr;
        if (!CreatePipe(&read_pipe, &write_pipe, &security, 1 << 20)) {
            return fail("CreatePipe failed ({})", GetLastError());
        }
        SetHandleInformation(read_pipe, HANDLE_FLAG_INHERIT, 0);

        HANDLE err_write_pipe = nullptr;
        if (!merge_error && error_output) {
            if (!CreatePipe(&err_read_pipe, &err_write_pipe, &security, 65536)) {
                DWORD err = GetLastError();
                CloseHandle(read_pipe);
                CloseHandle(write_pipe);
                return fail("CreatePipe(stderr) failed ({})", err);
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
            nullptr, cmdline.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
            nullptr, directory_wide.empty() ? nullptr : directory_wide.c_str(),
            &startup, &proc);
        if (!started) spawn_error = GetLastError();

        CloseHandle(write_pipe);
        if (err_write_pipe) CloseHandle(err_write_pipe);
        if (null_input != INVALID_HANDLE_VALUE) CloseHandle(null_input);
        if (null_error != INVALID_HANDLE_VALUE) CloseHandle(null_error);

        if (!started) {
            CloseHandle(read_pipe);
            if (err_read_pipe) CloseHandle(err_read_pipe);
            if (spawn_error == ERROR_FILE_NOT_FOUND) return fail("'{}' not found in PATH", arguments[0]);
            return fail("Failed to launch '{}' (error {})", arguments[0], spawn_error);
        }
    }

    std::optional<std::jthread> err_reader;
    if (err_read_pipe) {
        err_reader.emplace([err_read_pipe, error_output]() {
            char buffer[8192];
            DWORD bytes = 0;
            while (ReadFile(err_read_pipe, buffer, sizeof(buffer), &bytes, nullptr) && bytes > 0) {
                error_output->append(buffer, bytes);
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
    WaitForSingleObject(proc.hProcess, INFINITE);
    DWORD exit_code = 1;
    GetExitCodeProcess(proc.hProcess, &exit_code);
    CloseHandle(proc.hThread);
    CloseHandle(proc.hProcess);
    return int(exit_code);
#else
    std::vector<std::string> storage = arguments;
    std::vector<char*> argv;
    argv.reserve(storage.size() + 1);
    for (auto& arg : storage) argv.push_back(arg.data());
    argv.push_back(nullptr);

    std::string cwd_text = working_directory.empty() ? std::string{} : working_directory.native();
    const char* cwd_ptr = cwd_text.empty() ? nullptr : cwd_text.c_str();

    int out_pipe[2]{-1, -1};
    int err_pipe[2]{-1, -1};
    int exec_pipe[2]{-1, -1};
    pid_t child = -1;

    {
        std::lock_guard lock(spawn_mutex);
        if (!create_cloexec_pipe(out_pipe)) {
            return fail("pipe failed: {}", std::strerror(errno));
        }
        if (!merge_error && error_output && !create_cloexec_pipe(err_pipe)) {
            int err = errno;
            close(out_pipe[0]);
            close(out_pipe[1]);
            return fail("pipe(stderr) failed: {}", std::strerror(err));
        }
        if (!create_cloexec_pipe(exec_pipe)) {
            int err = errno;
            close(out_pipe[0]);
            close(out_pipe[1]);
            if (err_pipe[0] >= 0) { close(err_pipe[0]); close(err_pipe[1]); }
            return fail("pipe(exec) failed: {}", std::strerror(err));
        }

        child = fork();
        if (child < 0) {
            int err = errno;
            close(out_pipe[0]); close(out_pipe[1]);
            if (err_pipe[0] >= 0) { close(err_pipe[0]); close(err_pipe[1]); }
            close(exec_pipe[0]); close(exec_pipe[1]);
            return fail("fork failed: {}", std::strerror(err));
        }

        if (child == 0) {
            auto report_exit = [&](int err_code, int exit_val) {
                (void)write(exec_pipe[1], &err_code, sizeof(err_code));
                _exit(exit_val);
            };

            if (cwd_ptr && chdir(cwd_ptr) != 0) report_exit(errno, 126);

            if (int null_in = open("/dev/null", O_RDONLY); null_in >= 0) {
                redirect_fd(null_in, STDIN_FILENO);
                if (null_in > 2) close(null_in);
            }

            redirect_fd(out_pipe[1], STDOUT_FILENO);
            if (merge_error) {
                redirect_fd(out_pipe[1], STDERR_FILENO);
            } else if (err_pipe[1] >= 0) {
                redirect_fd(err_pipe[1], STDERR_FILENO);
            } else if (int null_err = open("/dev/null", O_WRONLY); null_err >= 0) {
                redirect_fd(null_err, STDERR_FILENO);
                if (null_err > 2) close(null_err);
            }

            execvp(argv[0], argv.data());
            report_exit(errno, errno == ENOENT ? 127 : 126);
        }

        close(out_pipe[1]);
        if (err_pipe[1] >= 0) close(err_pipe[1]);
        close(exec_pipe[1]);
    }

    int child_errno = 0;
    ssize_t exec_bytes = 0;
    do {
        exec_bytes = read(exec_pipe[0], &child_errno, sizeof(child_errno));
    } while (exec_bytes < 0 && errno == EINTR);
    close(exec_pipe[0]);

    if (exec_bytes == ssize_t(sizeof(child_errno))) {
        close(out_pipe[0]);
        if (err_pipe[0] >= 0) close(err_pipe[0]);
        int st = 0;
        while (waitpid(child, &st, 0) < 0 && errno == EINTR) {}
        if (child_errno == ENOENT) return fail("'{}' not found in PATH", arguments[0]);
        return fail("Failed to launch '{}': {}", arguments[0], std::strerror(child_errno));
    }

    std::optional<std::jthread> err_reader;
    if (err_pipe[0] >= 0) {
        int err_fd = err_pipe[0];
        err_reader.emplace([err_fd, error_output]() {
            char buffer[8192];
            for (;;) {
                ssize_t n = read(err_fd, buffer, sizeof(buffer));
                if (n < 0 && errno == EINTR) continue;
                if (n <= 0) break;
                error_output->append(buffer, std::size_t(n));
                if (error_output->size() > 65536) {
                    error_output->erase(0, error_output->size() - 32768);
                }
            }
            close(err_fd);
        });
    }

    std::uint8_t buffer[65536];
    for (;;) {
        ssize_t n = read(out_pipe[0], buffer, sizeof(buffer));
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        if (binary_output) {
            binary_output->insert(binary_output->end(), buffer, buffer + n);
        } else if (text_output) {
            text_output->append(reinterpret_cast<const char*>(buffer), std::size_t(n));
            if (merge_error && text_output->size() > 65536) {
                text_output->erase(0, text_output->size() - 32768);
            }
        }
    }

    close(out_pipe[0]);
    err_reader.reset();

    int st = 0;
    while (waitpid(child, &st, 0) < 0 && errno == EINTR) {}
    if (WIFEXITED(st)) return WEXITSTATUS(st);
    if (WIFSIGNALED(st)) return 128 + WTERMSIG(st);
    return 1;
#endif
}

} // namespace process

// --- Package manager discovery ---

export namespace package {

struct installer {
    std::string manager;
    std::vector<std::string> command;
};

std::optional<installer> find(std::string_view name) {
#if defined(_WIN32)
    if (name == "ffmpeg") {
        if (process::exists("winget")) return installer{"winget", {"winget", "install", "-e", "--id", "Gyan.FFmpeg"}};
        if (process::exists("scoop"))  return installer{"scoop",  {"scoop", "install", "ffmpeg"}};
        if (process::exists("choco"))  return installer{"choco",  {"choco", "install", "ffmpeg", "-y"}};
    }
#elif defined(__APPLE__)
    if (process::exists("brew")) return installer{"brew", {"brew", "install", std::string(name)}};
#else
    auto with_sudo = [](std::vector<std::string> cmd) {
        if (geteuid() != 0 && process::exists("sudo")) cmd.insert(cmd.begin(), "sudo");
        return cmd;
    };
    if (process::exists("apt-get")) return installer{"apt",    with_sudo({"apt-get", "install", "-y", std::string(name)})};
    if (process::exists("pacman"))  return installer{"pacman", with_sudo({"pacman", "-S", "--noconfirm", std::string(name)})};
    if (process::exists("dnf"))     return installer{"dnf",    with_sudo({"dnf", "install", "-y", std::string(name)})};
    if (process::exists("zypper"))  return installer{"zypper", with_sudo({"zypper", "install", "-y", std::string(name)})};
#endif
    return std::nullopt;
}

} // namespace package
