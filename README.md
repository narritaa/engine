# Preface

Script-driven video edit engine with a pure-RAM C++23 core shared between Native CLI and WebAssembly.

## Architecture

- `src/core/`: Pure-RAM C++23 modules (`text`, `defaults`, `gimbal`, `audio`, `script`, `subtitle`) — zero OS, filesystem, or FFmpeg dependencies.
- `src/host/`: Desktop/CLI layer (`platform`, `system`, `project`, `media`) for Windows/POSIX filesystem, FFmpeg/ffprobe filter builders, and streaming WAV I/O.
- `src/preview/`: Real-time stabilization preview (`backend` with Direct3D 11 + OpenGL fallback, `live`).
- `src/app/`: CLI workflow orchestrator (`render`, `scan`, `mix-audio`).
- `src/api.cpp`: Handle-based C ABI entry point (for WebAssembly / FFI hosts such as HTML-in-Canvas + WebCodecs).

## Build (Native)

System requirements: GCC 15+ (C++23 modules) and `ffmpeg`/`ffprobe` in `PATH` (auto-prompted or installed via `engine setup` / `--install`).

```bat
build.bat
build.bat clean && build.bat
```

## Build (WebAssembly)

```bat
python build_wasm.py --check   # Verify pure-RAM core + C ABI with local GCC 15+
python build_wasm.py           # Build build_wasm/engine.js + build_wasm/engine.wasm via Emscripten (em++)
```

## CLI

```text
engine setup
engine scan [--force-init]
engine live <video> <start> <end> [--resolution 360p] [--backend auto|d3d11|gl]
engine render [script.txt] [--resolution 360p|1080p|WxH] [--stabilize|--no-stabilize] [--codec auto|x264|qsv] [--crf N] [--workers N]
engine mix-audio <mix.txt> <output.wav>
```

- `setup`: Check and install missing runtime dependencies (`ffmpeg` / `ffprobe`). Any command also accepts `--install`.
- `scan`: Scan `media_dir`, generate `media_index.txt`, and create a starter script if missing.
- `live`: Open real-time gimbal stabilization preview for `<start>`..`<end>` (seconds). Uses Direct3D 11 by default on Windows (`auto`) with OpenGL fallback.
- `render`: Render script to `out/` (defaults to `default_script` in `project.cfg` and resolution in `defaults.cfg`).
- `mix-audio`: Mix audio tracks from `mix.txt` into a 48kHz stereo WAV.

## Live Controls

- `Space`: Play / Pause | `Left` / `Right`: ±1 frame (`+Shift`: ±15)
- `Q` / `W`: `radius` | `A` / `D`: `max_shift` | `Z` / `C`: `max_angle` | `E` / `R`: `strength` | `-` / `+`: `zoom`
- `J` / `L` / `I` / `K`: Nudge XY | `U` / `O`: Nudge angle (`+Shift`: all frames) | `0`: Reset nudge
- `B`: Toggle Raw | `G`: Grid 3×3 | `S`: Save | `ESC` / `X`: Quit

## Script Syntax

Fields are separated by `|` (escape with `\|`), comments start with `#`, and booleans accept `1/0`, `true/false`, `yes/no`, `on/off`.

```text
target 16:9 | journal
audio duck=-11.5 threshold=-34.0
speaker Tung | #8BE0FF

card intro | 2.5 | #181B19 | Title | [Subtitle] | [fade_in=.. fade_out=..]
photo p01 | img.jpg | 3.0 | [layout=inherit|journal|blur|full filter=.. fade_in=.. fade_out=..]
clip c01 | vid.mp4 | 0.0 | 8.5 | [speed=1.0 stabilize=gimbal|raw layout=.. filter=.. fade_in=.. fade_out=.. gain=.. mute_audio=0 mute_music=0 polish=1 clock=1|0|HH:MM radius=.. shift=.. angle=.. strength=.. zoom=..]

censor c01 | 2.5 | 0.6
subtitle c01 | 0.5 | 3.5 | Tung | Line 1 | [Line 2] | [size=.. y=.. slot=.. color=.. bold=1 italic=0]
note c01 | 0.5 | 4.0 | 72 | 48 | Line 1 | [Line 2] | [size=.. rotation=.. color=.. box=1 bold=0 italic=0]
sfx c01 | 0.5 | pop.wav | [source_start=.. duration=.. gain=.. fade_in=.. fade_out=..]
voiceover c01 | 0.2 | vo.wav | [source_start=.. duration=.. gain=.. fade_in=.. fade_out=.. polish=1]
music track.mp3 | from_id | to_id | source_start | volume_db | [fade_in] | [fade_out]
```

## Config

- `project.cfg`: Per-project configuration (`default_script`, `music_dir`, `media_dir`, `speaker`, `clock`).
- `defaults.cfg`: Optional hierarchical defaults (`video.*`, `gimbal.*`, `vidstab.*`, `encode.*`, `audio.*`, `layout.*`, `preview.*`).

## C ABI / WASM Exports (`src/api.cpp`)

- Memory & result: `mem_alloc`, `mem_free`, `last_error`, `result_ptr`, `result_size`
- Script & subtitles: `script_parse_json`, `subtitles_build`
- Motion & gimbal: `tracker_create`, `tracker_push_luma`, `tracker_push_rgba`, `tracker_finish`, `tracker_destroy`, `trf_parse`, `trf_frame_count`, `trf_frame_width`, `trf_frame_height`, `trf_solve`, `trf_destroy`
- Audio DSP: `mixer_create`, `mixer_lookahead_frames`, `mixer_process_f32`, `mixer_flush_f32`, `mixer_destroy`
