import std;
import core.text;
import core.system;
import media.project;
import preview.live;
import app.render;

void install_cli_sink() {
    bool color_out = terminal::interactive(terminal::stream::output);
    bool color_err = terminal::interactive(terminal::stream::error);

    set_diag_sink([color_out, color_err](const diag_message& msg) {
        std::ostream& out = (msg.level == diag_level::warn || msg.level == diag_level::error)
            ? std::cerr
            : std::cout;
        bool use_color = (msg.level == diag_level::warn || msg.level == diag_level::error)
            ? color_err
            : color_out;

        std::string_view tag = "Info";
        std::string_view color = "\x1b[36m";
        switch (msg.level) {
            case diag_level::info:  tag = "Info";  color = "\x1b[36m"; break;
            case diag_level::ok:    tag = "OK";    color = "\x1b[32m"; break;
            case diag_level::warn:  tag = "Warn";  color = "\x1b[33m"; break;
            case diag_level::error: tag = "Error"; color = "\x1b[31m"; break;
        }

        if (use_color) out << color << "[" << tag << "]\x1b[0m " << msg.text << "\n" << std::flush;
        else           out << "[" << tag << "] " << msg.text << "\n" << std::flush;
    });
}

void print_usage() {
    std::cout << "Usage:\n"
              << "  engine setup\n"
              << "  engine scan [--force-init]\n"
              << "  engine live <video> <start> <end> [--resolution 360p] [--backend auto|d3d11|gl]\n"
              << "  engine render [script.txt] [--resolution 360p|1080p|WxH] [--stabilize|--no-stabilize] [--codec auto|x264|qsv] [--crf N] [--workers N]\n"
              << "  engine mix-audio <mix.txt> <output.wav>\n"
              << "Options:\n"
              << "  --install  Auto-install missing runtime packages (ffmpeg)\n";
}

int main(int argc, char** argv) {
    terminal::setup();
    install_cli_sink();

    auto raw_args = process::arguments(argc, argv);
    bool auto_install = false;
    std::vector<std::string> args;
    args.reserve(raw_args.size());
    for (std::size_t i = 0; i < raw_args.size(); ++i) {
        if (i > 0 && raw_args[i] == "--install") {
            auto_install = true;
        } else {
            args.push_back(std::move(raw_args[i]));
        }
    }

    if (args.size() < 2 || args[1] == "-h" || args[1] == "--help") {
        print_usage();
        return args.size() < 2 ? 2 : 0;
    }

    const std::string& command = args[1];
    if (command == "setup") {
        if (auto st = ensure_ffmpeg(true); !st) {
            emit(diag_level::error, "{}", st.error());
            return 1;
        }
        return 0;
    }

    if (command != "scan" && command != "live" && command != "render" && command != "mix-audio") {
        emit(diag_level::error, "Unknown command: {}", command);
        return 2;
    }

    if (auto st = ensure_ffmpeg(auto_install); !st) {
        emit(diag_level::error, "{}", st.error());
        return 1;
    }

    auto ws = workspace::open();
    if (!ws) {
        emit(diag_level::error, "{}", ws.error());
        return 1;
    }

    status st;
    if (command == "scan") {
        st = run_scan(*ws, args);
    } else if (command == "live") {
        st = run_live(*ws, args);
    } else if (command == "render") {
        st = run_render(*ws, args);
    } else {
        st = run_mix_audio(*ws, args);
    }

    if (!st) {
        emit(diag_level::error, "{}", st.error());
        return 1;
    }
    return 0;
}
