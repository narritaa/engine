from pathlib import Path
import os
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parent
OUT_DIR = ROOT / "build/wasm"

CORE_MODULES = [
    "src/core/text.cppm",
    "src/core/defaults.cppm",
    "src/core/gimbal.cppm",
    "src/core/audio.cppm",
    "src/core/script.cppm",
    "src/core/subtitle.cppm",
]

PRELUDE = "\n".join([
    "#include <algorithm>",
    "#include <array>",
    "#include <bit>",
    "#include <cctype>",
    "#include <charconv>",
    "#include <cmath>",
    "#include <cstdint>",
    "#include <cstdlib>",
    "#include <cstring>",
    "#include <expected>",
    "#include <format>",
    "#include <functional>",
    "#include <initializer_list>",
    "#include <iterator>",
    "#include <limits>",
    "#include <memory>",
    "#include <mutex>",
    "#include <numbers>",
    "#include <optional>",
    "#include <ranges>",
    "#include <span>",
    "#include <string>",
    "#include <string_view>",
    "#include <tuple>",
    "#include <unordered_map>",
    "#include <utility>",
    "#include <vector>",
]) + "\n"

EXPORTED_FUNCTIONS = [
    "_mem_alloc", "_mem_free", "_last_error", "_result_ptr", "_result_size",
    "_script_parse_json", "_subtitles_build",
    "_tracker_create", "_tracker_push_luma", "_tracker_push_rgba",
    "_tracker_finish", "_tracker_destroy",
    "_trf_parse", "_trf_frame_count", "_trf_frame_width", "_trf_frame_height",
    "_trf_solve", "_trf_destroy",
    "_mixer_create", "_mixer_lookahead_frames", "_mixer_process_f32",
    "_mixer_flush_f32", "_mixer_destroy",
]

EXPORTED_RUNTIME_METHODS = [
    "HEAPU8", "HEAPF32", "HEAPF64",
    "UTF8ToString", "stringToUTF8", "lengthBytesUTF8",
]


def strip_module_syntax(source: str) -> str:
    out_lines: list[str] = []
    for line in source.splitlines():
        if re.match(r"^\s*(export\s+)?module\b", line):
            continue
        if re.match(r"^\s*(export\s+)?import\b", line):
            continue
        line = re.sub(r"^export\s+", "", line)
        out_lines.append(line)
    return "\n".join(out_lines) + "\n"


def generate_unity() -> Path:
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    parts = [PRELUDE]
    for rel in CORE_MODULES:
        src = (ROOT / rel).read_text(encoding="utf-8")
        parts.append(f"// === {rel} ===\n" + strip_module_syntax(src))
    parts.append("// === src/api.cpp ===\n" + (ROOT / "src/api.cpp").read_text(encoding="utf-8"))

    unity_path = OUT_DIR / "engine_wasm.cpp"
    unity_path.write_text("\n".join(parts), encoding="utf-8", newline="\n")
    return unity_path


def find_native_gcc15() -> str | None:
    candidates = []
    if env := os.environ.get("Compiler"):
        candidates.append(env)
    if found := shutil.which("g++"):
        candidates.append(found)
    if Path(r"D:\GCC\bin\g++.exe").is_file():
        candidates.append(r"D:\GCC\bin\g++.exe")
    for exe in candidates:
        try:
            ver = subprocess.check_output([exe, "-dumpversion"], text=True, stderr=subprocess.DEVNULL).strip()
            if int(ver.split(".")[0]) >= 15:
                return exe
        except Exception:
            continue
    return None


def main() -> int:
    unity = generate_unity()
    print(f"[Unity] Generated {unity.relative_to(ROOT)}")

    if "--check" in sys.argv:
        gcc = find_native_gcc15()
        if not gcc:
            print("[Error] GCC 15+ not found for --check.")
            return 1
        cmd = [gcc, "-O2", "-std=c++23", "-c", str(unity), "-o", str(OUT_DIR / "engine_wasm.o")]
        print("[Check]", " ".join(cmd))
        return subprocess.call(cmd)

    empp = shutil.which("em++")
    if not empp:
        print("[Error] em++ (Emscripten SDK) not found in PATH.")
        print("        Install emsdk or run 'python build_wasm.py --check' to verify pure-RAM core compiles.")
        return 1

    out_js = OUT_DIR / "engine.js"
    cmd = [
        empp, "-O3", "-std=c++23", "-msimd128",
        str(unity),
        "-sMODULARIZE=1",
        "-sEXPORT_ES6=1",
        "-sALLOW_MEMORY_GROWTH=1",
        "-sENVIRONMENT=web,worker",
        "-sNO_FILESYSTEM=1",
        "-sEXPORTED_FUNCTIONS=" + ",".join(EXPORTED_FUNCTIONS),
        "-sEXPORTED_RUNTIME_METHODS=" + ",".join(EXPORTED_RUNTIME_METHODS),
        "-o", str(out_js),
    ]
    print("[Build WASM]", out_js.relative_to(ROOT))
    rc = subprocess.call(cmd)
    if rc == 0:
        print(f"[Done] Built {out_js.relative_to(ROOT)} + build_wasm/engine.wasm")
    return rc


if __name__ == "__main__":
    sys.exit(main())
