// WaveQuenchCLI: the command line side of Wave Quench.
//   WaveQuenchCLI info    <files...>
//   WaveQuenchCLI events  <files...>
//   WaveQuenchCLI find    <folders...> --event <text>
//   WaveQuenchCLI extract <files...> -o <folder> [--format wem|wav|flac|ogg|mp3] [--names] [encoding]
//   WaveQuenchCLI replace <files...> --id <wem id> --wem <file> -o <folder>
//   WaveQuenchCLI replace <files...> --folder <sounds> -o <folder> [--top-only] [--every-wem]
//   WaveQuenchCLI variant <files...> --container <id> [--add <sound>]... [--remove <sound id>]...
//                  [--weight <sound id>=<weight>]... -o <folder> [--switch <id>] [--stream] [--drop-references]
//   WaveQuenchCLI encode  <files...> --id <wem id> --wem <sound> [-o <file.wem>]
//   WaveQuenchCLI dump    <files...> -o <file.xml>
//   WaveQuenchCLI wav     <files...> --id <wem id> [-o <file.wav>]
//   WaveQuenchCLI project <files...> -o <folder> [--wwise <version>]
//   WaveQuenchCLI apply   <file.wqmod> [-o <folder>]
//   WaveQuenchCLI convert <sounds or folders...> -o <folder> --format wav|flac|ogg|wem|mp3 [encoding]
//                  [--top-only] [--skip-existing]
// Encoding: --bits 16|24|32, --quality -1..10 (Ogg; .wem 0..10), --bitrate <kbps> or --vbr 0..9 (MP3),
// --rate <Hz>, --channels <n>.
// Files are banks, packages, loose .wem or folders with them. A sound that
// isn't a .wem (WAV, Ogg, FLAC, MP3...) is encoded like the original. With
// --folder each sound finds its .wem by its name (core/replace_matching.h):
// "<id>", "<name> [<id>]", an event or a sound. Names are
// loaded from the files next to the banks and wwnames.db3 next to WaveQuenchCLI;
// --wqn <file.wqn> (may repeat) adds a name base, for every command;
// --packed-banks opens the banks a package keeps without a .bnk next to it;
// --linked opens the .pck and <id>.wem next to the banks that hold their
// streamed .wem (core/linked_files.h), else a note names them.
// replace --other-banks opens the banks next to them that keep or play the
// replaced .wem too (load_sharing_banks), else a note names them.
// --event <text> opens of the folders only the banks with such an event, by
// their SoundbanksInfo reports (core/event_index.h); find lists them.
// --language <name> picks the voices of one language (Workspace::voice_language).

#include "commands.h"
#include "common.h"
#include "options.h"

#include <exception>
#include <filesystem>
#include <iostream>

#ifdef _WIN32
#include <windows.h>
#endif

namespace wq::cli {

namespace {

int run(Options& options) {
    if (options.command == "convert") {
        return convert(options);
    }
    if (options.command == "find") {
        return find(options);
    }
    if (options.command == "apply") {
        return apply(options);
    }
    if (options.command != "info" && options.command != "events" && options.command != "extract" &&
        options.command != "replace" && options.command != "variant" && options.command != "encode" &&
        options.command != "dump" &&
        options.command != "wav" && options.command != "project") {
        return usage();
    }
    auto workspace = open_workspace(options);
    if (workspace.empty()) {
        std::cerr << "nothing loaded\n";
        return 1;
    }
    if (options.command == "info") {
        return info(workspace);
    }
    if (options.command == "events") {
        return events(workspace);
    }
    if (options.command == "extract") {
        return extract(workspace, options);
    }
    if (options.command == "replace") {
        return replace(workspace, options);
    }
    if (options.command == "variant") {
        return variant(workspace, options);
    }
    if (options.command == "encode") {
        return encode(workspace, options);
    }
    if (options.command == "wav") {
        return wav(workspace, options);
    }
    if (options.command == "project") {
        return project(workspace, options);
    }
    return dump(workspace, options);
}

}  // namespace

}  // namespace wq::cli

using wq::cli::parse_arguments;
using wq::cli::run;
using wq::cli::usage;

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
#else
int main(int argc, char** argv) {
#endif
    auto options = parse_arguments({argv + 1, argv + argc});
    if (!options) {
        return usage();
    }
    options->program_folder = std::filesystem::path(argv[0]).parent_path();
    try {
        return run(*options);
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << '\n';
        return 1;
    }
}
