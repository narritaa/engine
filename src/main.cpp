import std;
import core.text;
import core.system;
import media.project;
import preview.live;
import app.render;

int main(int argc, char** argv) {
    initialize_console();
    auto arguments = command_arguments(argc, argv);
    if (arguments.size() < 2) {
        std::cout << "Usage:\n"
                  << "  engine scan [--force-init]\n"
                  << "  engine live <video> <start> <end> [--resolution 360p]\n"
                  << "  engine render [script.txt] [--resolution 360p|1080p|WxH] [--stabilize|--no-stabilize] [--codec auto|x264|qsv] [--crf N] [--workers N]\n"
                  << "  engine mix-audio <mix.txt> <output.wav>\n";
        return 2;
    }

    auto workspace = Workspace::open();
    if (!workspace) {
        std::cerr << "[Error] " << workspace.error() << "\n";
        return 1;
    }

    const std::string& command = arguments[1];
    Status status;
    if (command == "scan") {
        status = run_scan(*workspace, arguments);
    } else if (command == "live") {
        status = run_live(*workspace, arguments);
    } else if (command == "render") {
        status = run_render(*workspace, arguments);
    } else if (command == "mix-audio") {
        status = run_mix_audio(*workspace, arguments);
    } else {
        std::cerr << "[Error] Unknown command: " << command << "\n";
        return 2;
    }

    if (!status) {
        std::cerr << "[Error] " << status.error() << "\n";
        return 1;
    }
    return 0;
}