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
// --event <text> opens of the folders only the banks with such an event, by
// their SoundbanksInfo reports (core/event_index.h); find lists them.

#include "core/event_index.h"
#include "core/event_tree.h"
#include "core/files.h"
#include "core/linked_files.h"
#include "core/loader.h"
#include "core/node_text.h"
#include "core/replace_matching.h"
#include "core/variants.h"
#include "core/workspace.h"

#include "audio/batch_convert.h"
#include "audio/batch_replace.h"
#include "audio/decoder.h"
#include "audio/media_export.h"
#include "audio/replacement.h"
#include "audio/sound_format.h"

#include "project/project_export.h"

#include <wwiser/errors.h>
#include <wwiser/hierarchy.h>
#include <wwiser/parser.h>
#include <wwiser/references.h>
#include <wwiser/wem.h>
#include <wwiser/xml_dumper.h>

#include <charconv>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <format>
#include <iostream>
#include <optional>
#include <span>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

namespace {

using wwiser::path_to_utf8;

struct Options {
    std::string command;
    std::vector<std::filesystem::path> inputs;
    std::filesystem::path output;
    std::filesystem::path wem;
    std::filesystem::path folder;  // replace: sounds matched by their names
    bool every_wem = false;        // replace --folder: a name of several .wem replaces all
    std::optional<std::int64_t> id;
    // variant: the container, sounds to add and ids of sounds to remove
    std::optional<std::int64_t> container;
    std::vector<std::filesystem::path> add;
    std::vector<std::int64_t> remove;
    std::vector<std::pair<std::int64_t, double>> weights;  // sound id, weight as Wwise shows it
    std::optional<std::int64_t> switch_id;
    bool stream = false;
    bool drop_references = false;
    std::filesystem::path program_folder;
    std::vector<std::filesystem::path> name_bases;  // --wqn
    bool packed_banks = false;                      // the banks kept only in the packages too
    bool linked = false;                            // the files with the streamed .wem of the banks too
    std::optional<std::string> event;               // only the banks with such an event
    std::string wwise;                              // project: the version of Wwise
    // extract and convert
    std::string format;  // "wem" or a sound format
    bool names = false;
    bool top_only = false;
    bool skip_existing = false;
    std::optional<int> bits;
    std::optional<float> quality;
    std::optional<int> bitrate;  // MP3: constant
    std::optional<int> vbr;      // MP3: variable, LAME's -V
    int rate = 0;
    int channels = 0;
};

int usage() {
    std::cerr << "usage:\n"
                 "  WaveQuenchCLI info    <files...>\n"
                 "  WaveQuenchCLI events  <files...>\n"
                 "  WaveQuenchCLI find    <folders...> --event <text>   (banks by SoundbanksInfo, not loaded)\n"
                 "  WaveQuenchCLI extract <files...> -o <folder> [--format wem|wav|flac|ogg|mp3] [--names]\n"
                 "                 [encoding]   (--format wem: the .wem as it is)\n"
                 "  WaveQuenchCLI replace <files...> --id <wem id> --wem <file> -o <folder>\n"
                 "  WaveQuenchCLI replace <files...> --folder <sounds> -o <folder> [--top-only] [--every-wem]\n"
                 "  WaveQuenchCLI variant <files...> --container <id> [--add <sound>]... [--remove <sound id>]...\n"
                 "                 [--weight <sound id>=<weight>]... -o <folder> [--switch <id>] [--stream]\n"
                 "                 [--drop-references]\n"
                 "                 (sounds of a Random/Sequence, Switch or Blend container)\n"
                 "  WaveQuenchCLI encode  <files...> --id <wem id> --wem <sound> [-o <file.wem>]\n"
                 "  WaveQuenchCLI dump    <files...> -o <file.xml>\n"
                 "  WaveQuenchCLI wav     <files...> --id <wem id> [-o <file.wav>]\n"
                 "  WaveQuenchCLI project <files...> -o <folder> [--wwise 2019.2]   (a Wwise project)\n"
                 "  WaveQuenchCLI convert <sounds or folders...> -o <folder> --format wav|flac|ogg|wem|mp3\n"
                 "                 [encoding] [--top-only] [--skip-existing]\n"
                 "files are .bnk, .pck, <id>.wem or folders with them; a --wem that isn't\n"
                 "a .wem (wav, ogg, flac, mp3...) is encoded like the original\n"
                 "encoding: --bits 16|24|32 (WAV; FLAC 16|24), --quality -1..10 (Ogg, default 6),\n"
                 "          --quality 0..10 (.wem, whole, as in Wwise; default 7),\n"
                 "          --bitrate <kbps> (MP3 constant, up to 320) or --vbr 0..9 (MP3 variable,\n"
                 "          0 best, default 2), --rate <Hz>, --channels <n>; without them the source's\n"
                 "convert --format wem: a new Wwise Vorbis .wem, mono or stereo, 8000-48000 Hz\n"
                 "extract --names: files \"<sound or event name> [<id>]\" instead of \"<id>\"\n"
                 "replace --folder: \"<id>\", \"<name> [<id>]\", \"<event>\" or \"<sound>\" find their .wem;\n"
                 "          --every-wem: a name of several .wem (variations) replaces all of them\n"
                 "variant --switch: the switch that plays the added sounds (Switch containers);\n"
                 "          --stream: their .wem in the package of the copied sound (its start\n"
                 "          also in the bank if the copied sound keeps one there);\n"
                 "          --drop-references: removed sounds leave actions, events and other lists;\n"
                 "          --weight: the share of plays of a sound in Random mode, 0.001..100 as in Wwise\n"
                 "--wqn <file.wqn>: a name base (may repeat), e.g. WaveQuench/names/wotb_events.wqn\n"
                 "--packed-banks: also the banks a .pck keeps without a .bnk of their own; a change\n"
                 "          of such a bank is saved into its .pck\n"
                 "--linked: also the .pck and <id>.wem next to the banks (in their folder and one up)\n"
                 "          that hold the streamed .wem of the banks\n"
                 "--event <text>: of the folders, only the banks with an event whose name has the text\n"
                 "          (or whose id it is), found in the SoundbanksInfo reports (.json, else .xml)\n";
    return 2;
}

std::optional<std::int64_t> parse_id(const std::string& text) {
    std::uint32_t id = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), id);
    if (error != std::errc{} || end != text.data() + text.size()) {
        return std::nullopt;
    }
    return id;
}

// "123456=25": a sound and its weight.
std::optional<std::pair<std::int64_t, double>> parse_weight(const std::string& text) {
    const auto equals = text.find('=');
    if (equals == std::string::npos) {
        return std::nullopt;
    }
    const auto id = parse_id(text.substr(0, equals));
    double weight = 0;
    const char* first = text.data() + equals + 1;
    const char* last = text.data() + text.size();
    const auto [end, error] = std::from_chars(first, last, weight);
    if (!id || error != std::errc{} || end != last) {
        return std::nullopt;
    }
    return std::pair(*id, weight);
}

template <class Number>
std::optional<Number> parse_number(const std::string& text) {
    Number value{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size()) {
        return std::nullopt;
    }
    return value;
}

// The options with a number; false if the value isn't one.
bool parse_number_option(const std::string& arg, const std::string& value, Options& options) {
    if (arg == "--quality") {
        options.quality = parse_number<float>(value);
        return options.quality.has_value();
    }
    const auto number = parse_number<int>(value);
    if (!number) {
        return false;
    }
    if (arg == "--bits") {
        options.bits = *number;
    } else if (arg == "--bitrate") {
        options.bitrate = *number;
    } else if (arg == "--vbr") {
        options.vbr = *number;
    } else if (arg == "--rate") {
        options.rate = *number;
    } else {
        options.channels = *number;
    }
    return true;
}

std::optional<Options> parse_arguments(const std::vector<std::filesystem::path>& args) {
    if (args.empty()) {
        return std::nullopt;
    }
    Options options;
    options.command = path_to_utf8(args[0]);
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string arg = path_to_utf8(args[i]);
        const bool has_value = i + 1 < args.size();
        if (arg == "-o" && has_value) {
            options.output = args[++i];
        } else if (arg == "--wem" && has_value) {
            options.wem = args[++i];
        } else if (arg == "--id" && has_value) {
            options.id = parse_id(path_to_utf8(args[++i]));
            if (!options.id) {
                return std::nullopt;
            }
        } else if (arg == "--container" && has_value) {
            options.container = parse_id(path_to_utf8(args[++i]));
            if (!options.container) {
                return std::nullopt;
            }
        } else if (arg == "--switch" && has_value) {
            options.switch_id = parse_id(path_to_utf8(args[++i]));
            if (!options.switch_id) {
                return std::nullopt;
            }
        } else if (arg == "--stream") {
            options.stream = true;
        } else if (arg == "--drop-references") {
            options.drop_references = true;
        } else if (arg == "--add" && has_value) {
            options.add.push_back(args[++i]);
        } else if (arg == "--remove" && has_value) {
            const auto id = parse_id(path_to_utf8(args[++i]));
            if (!id) {
                return std::nullopt;
            }
            options.remove.push_back(*id);
        } else if (arg == "--weight" && has_value) {
            const auto weight = parse_weight(path_to_utf8(args[++i]));
            if (!weight) {
                return std::nullopt;
            }
            options.weights.push_back(*weight);
        } else if (arg == "--folder" && has_value) {
            options.folder = args[++i];
        } else if (arg == "--every-wem") {
            options.every_wem = true;
        } else if (arg == "--format" && has_value) {
            options.format = path_to_utf8(args[++i]);
        } else if ((arg == "--bits" || arg == "--quality" || arg == "--bitrate" || arg == "--vbr" || arg == "--rate" ||
                    arg == "--channels") &&
                   has_value) {
            if (!parse_number_option(arg, path_to_utf8(args[++i]), options)) {
                return std::nullopt;
            }
        } else if (arg == "--wqn" && has_value) {
            options.name_bases.push_back(args[++i]);
        } else if (arg == "--wwise" && has_value) {
            options.wwise = path_to_utf8(args[++i]);
        } else if (arg == "--packed-banks") {
            options.packed_banks = true;
        } else if (arg == "--linked") {
            options.linked = true;
        } else if (arg == "--event" && has_value) {
            options.event = path_to_utf8(args[++i]);
        } else if (arg == "--names") {
            options.names = true;
        } else if (arg == "--top-only") {
            options.top_only = true;
        } else if (arg == "--skip-existing") {
            options.skip_existing = true;
        } else {
            options.inputs.push_back(args[i]);
        }
    }
    if (options.inputs.empty()) {
        return std::nullopt;
    }
    return options;
}

void print_log(wwiser::LogLevel level, std::string_view message) {
    if (level >= wwiser::LogLevel::Warning) {
        std::cerr << (level == wwiser::LogLevel::Error ? "error: " : "warning: ") << message << '\n';
    }
}

void use_names(wq::Workspace& workspace, const wq::NameSet& names) {
    const auto coverage = wq::name_coverage(workspace.roots(), *names.names);
    workspace.set_names(names.names, coverage);
}

std::string file_list(std::span<const wq::InputFile> files) {
    std::string list;
    for (const auto& file : files) {
        list += (list.empty() ? "" : ", ") + path_to_utf8(file.file.filename());
    }
    return list;
}

// The files next to the new banks with their streamed .wem: opened with
// --linked, else named in a note.
void open_linked(wq::Workspace& workspace, std::span<const std::size_t> banks, bool open) {
    const auto linked = wq::find_linked_files(workspace, banks, print_log);
    if (linked.empty()) {
        return;
    }
    if (open) {
        workspace.add(wq::load_inputs(linked.inputs(), print_log));
        return;
    }
    std::string files = file_list(linked.packages);
    if (!linked.media.empty()) {
        files += std::format("{}{} loose .wem", files.empty() ? "" : ", ", linked.media.size());
    }
    std::cerr << std::format("note: {} of the {} streamed .wem the open files lack lie next to the banks: {} "
                             "(--linked opens them)\n",
                             linked.found, linked.missing, files);
}

// "A_Car_Hands_SteerAngle [1660413049]  AB_Car.bnk", "... (in ambient.pck)".
std::string hit_line(const wq::EventIndex& index, std::size_t hit) {
    const auto& event = index.events()[hit];
    const auto& bank = index.banks()[event.bank];
    auto line = std::format("{} [{}]  {}", event.name, event.id,
                            path_to_utf8(bank.file.lexically_relative(index.folder())));
    if (!bank.exists) {
        line += bank.package.empty() ? " (no file)" : std::format(" (in {})", path_to_utf8(bank.package.filename()));
    }
    return line;
}

wq::EventIndex event_index(const std::filesystem::path& folder) {
    auto index = wq::EventIndex::build(folder, print_log);
    std::cerr << std::format("{}: {} events in {} banks, from {} reports\n", path_to_utf8(folder),
                             index.events().size(), index.banks().size(), index.reports());
    return index;
}

int find(const Options& options) {
    if (!options.event) {
        return usage();
    }
    std::size_t total = 0;
    for (const auto& path : options.inputs) {
        const auto index = event_index(std::filesystem::is_directory(path) ? path : path.parent_path());
        const auto hits = index.find(*options.event, SIZE_MAX);
        for (const auto hit : hits) {
            std::cout << hit_line(index, hit) << '\n';
        }
        total += hits.size();
        if (const auto absent = index.find(*options.event, SIZE_MAX, true).size() - hits.size(); absent != 0) {
            std::cerr << std::format("{} more in banks the folder doesn't have (other languages?)\n", absent);
        }
    }
    std::cout << std::format("{} found\n", total);
    return total == 0 ? 1 : 0;
}

// The files to open: with --event, of each folder only the banks with
// such an event, and the packed banks among them to open after.
std::vector<wq::InputFile> chosen_inputs(const Options& options, std::vector<wq::PackedBankRef>& packed) {
    if (!options.event) {
        return wq::collect_inputs(options.inputs);
    }
    std::vector<wq::InputFile> inputs;
    for (const auto& path : options.inputs) {
        if (!std::filesystem::is_directory(path)) {
            std::ranges::move(wq::collect_inputs(std::span(&path, 1)), std::back_inserter(inputs));
            continue;
        }
        const auto index = event_index(path);
        const auto hits = index.find(*options.event, SIZE_MAX);
        auto opening = index.opening(hits);
        if (opening.missing != 0) {
            std::cerr << std::format("warning: {} banks with the event are neither on disk nor in a package\n",
                                     opening.missing);
        }
        std::cerr << std::format("{} events found, opening {}\n", hits.size(), file_list(opening.inputs));
        std::ranges::move(opening.inputs, std::back_inserter(inputs));
        std::ranges::move(opening.packed, std::back_inserter(packed));
    }
    return inputs;
}

wq::Workspace open_workspace(const Options& options) {
    wq::Workspace workspace(print_log);
    std::vector<wq::PackedBankRef> packed_refs;
    const auto inputs = chosen_inputs(options, packed_refs);
    auto banks = workspace.add(wq::load_inputs(inputs, print_log));
    if (const auto packed = wq::packed_inputs(workspace, packed_refs); !packed.empty()) {
        const auto before = workspace.banks().size();
        workspace.add(wq::load_packed_banks(packed, print_log));
        for (auto i = before; i < workspace.banks().size(); ++i) {
            banks.push_back(i);
        }
    }
    open_linked(workspace, banks, options.linked);

    wq::NameSources sources;
    sources.lists.push_back(options.program_folder / "wwnames.txt");
    sources.database = wq::load_name_db(options.program_folder / "wwnames.db3", print_log);
    sources.bases = options.name_bases;
    sources.package_folders = workspace.package_folders();
    auto names = wq::load_names(workspace.roots(), sources, print_log);
    use_names(workspace, names);
    if (options.packed_banks) {
        // Named by the names found so far; their objects are named after.
        std::vector<wq::PackedBankInput> packed;
        for (std::size_t i = 0; i < workspace.packages().size(); ++i) {
            for (auto& input : workspace.packed_bank_inputs(i)) {
                packed.push_back(std::move(input));
            }
        }
        if (!packed.empty()) {
            const auto before = workspace.banks().size();
            workspace.add(wq::load_packed_banks(packed, print_log));
            const auto roots = workspace.roots();
            wq::add_names(names, std::span(roots).subspan(before), sources, print_log);
            use_names(workspace, names);
        }
    }
    return workspace;
}

std::string wem_text(std::span<const std::uint8_t> bytes) {
    const auto info = wwiser::read_wem_info(bytes);
    if (!info) {
        return "not a RIFF .wem";
    }
    const auto seconds = info->seconds();
    return std::format("{}, {} ch, {} Hz{}", info->codec(), info->channels, info->sample_rate,
                       seconds ? std::format(", {}{:.2f} s", info->exact_length() ? "" : "~", *seconds) : "");
}

std::string issue_text(const wq::Issue& issue) {
    switch (issue.kind) {
        case wq::IssueKind::NotWem: return "the new file isn't a RIFF .wem";
        case wq::IssueKind::CodecChanged:
            return std::format("codec {} instead of {}", issue.after->codec(), issue.before->codec());
        case wq::IssueKind::ChannelsChanged:
            return std::format("{} channels instead of {}", issue.after->channels, issue.before->channels);
        case wq::IssueKind::SampleRateChanged:
            return std::format("{} Hz instead of {}", issue.after->sample_rate, issue.before->sample_rate);
        case wq::IssueKind::StreamedPartMissing:
            return "the bank keeps only the start of this .wem: load the .pck or .wem with the rest too";
        case wq::IssueKind::FirstStreamedInBank:
            return "the first streamed sound of its bank: a game that opens packages by SoundbanksInfo "
                   "may not open one for this bank, keep the sound in the bank if it stays silent";
    }
    return {};
}

// ---------------------------------------------------------------- commands

int info(const wq::Workspace& workspace) {
    for (const auto& bank : workspace.banks()) {
        const auto& root = *bank.root;
        const auto media = workspace.file_media({wq::FileKind::Bank, workspace.bank_index(root).value()});
        std::cout << std::format("{}: bank v{}, id {}, {} errors, {} .wem\n", root.filename(), root.version(),
                                 root.id().value_or(0), root.error_count(), media.size());
    }
    for (std::size_t i = 0; i < workspace.packages().size(); ++i) {
        const auto& package = *workspace.packages()[i].package;
        std::cout << std::format("{}: package v{}, {} banks, {} .wem, {} externals, {} languages\n",
                                 workspace.file_name({wq::FileKind::Package, i}), package.version(),
                                 package.entries(wwiser::PackageTable::Banks).size(),
                                 package.entries(wwiser::PackageTable::Sounds).size(),
                                 package.entries(wwiser::PackageTable::Externals).size(), package.languages().size());
    }
    if (!workspace.media_files().empty()) {
        std::cout << workspace.media_files().size() << " loose .wem\n";
    }
    const auto coverage = workspace.coverage();
    std::cout << std::format("names: {} of {} objects\n", coverage.named, coverage.total);
    return 0;
}

std::string node_line(const wq::Workspace& workspace, const wq::EventNode& node) {
    if (node.media) {
        const auto locations = workspace.locate_media(node.media->source_id);
        std::string places;
        for (const auto& location : locations) {
            places += (places.empty() ? "" : ", ") + workspace.location_name(location);
        }
        return std::format("{}.wem [{}] {}", node.media->source_id, wq::storage_name(node.media->storage),
                           places.empty() ? "(not loaded)" : places);
    }
    const auto& object = *node.object;
    const auto* id = wwiser::Hierarchy::id_field(object);
    const auto name = wq::object_name(object);
    const auto action = wq::action_type(object);
    return std::format("{}{} {}{}", wq::object_kind(object), action.empty() ? "" : " " + action,
                       id ? wwiser::python_str(id->value()) : "?", name.empty() ? "" : " " + name);
}

void print_tree(const wq::Workspace& workspace, const wq::EventNode& node, int depth,
                std::unordered_set<const wwiser::Object*>& path) {
    std::cout << std::string(static_cast<std::size_t>(depth) * 2, ' ') << node_line(workspace, node) << '\n';
    if (node.media || !path.insert(node.object).second) {
        return;
    }
    for (const auto& child : wq::event_children(workspace.hierarchy(), node)) {
        print_tree(workspace, child, depth + 1, path);
    }
    path.erase(node.object);
}

int events(const wq::Workspace& workspace) {
    for (const auto* event : workspace.hierarchy().events()) {
        std::unordered_set<const wwiser::Object*> path;
        print_tree(workspace, {event, std::nullopt}, 0, path);
    }
    return 0;
}

// The settings of --format and the encoding options.
wq::audio::EncodeSettings sound_settings(const Options& options) {
    const auto format = wq::audio::parse_sound_format(options.format);
    if (!format) {
        throw std::invalid_argument("unknown --format " + options.format + ": wav, flac, ogg, wem or mp3");
    }
    wq::audio::EncodeSettings settings;
    settings.format = *format;
    settings.bits = options.bits.value_or(16);
    settings.quality = options.quality.value_or(wq::audio::default_quality(*format));
    settings.mp3.bitrate = options.bitrate.value_or(0);
    settings.mp3.vbr = options.vbr.value_or(settings.mp3.vbr);
    settings.sample_rate = options.rate;
    settings.channels = options.channels;
    wq::audio::validate(settings);
    return settings;
}

// extract: none for "wem", the .wem as it is.
std::optional<wq::audio::EncodeSettings> encode_settings(const Options& options) {
    if (options.format.empty() || options.format == "wem") {
        return std::nullopt;
    }
    return sound_settings(options);
}

// Prints "done/total" now and then on one line.
wq::audio::ConvertProgress console_progress() {
    return [](std::size_t done, std::size_t total) {
        if (done == total || done % 50 == 0) {
            std::cerr << std::format("\r{}/{}", done, total) << (done == total ? "\n" : "") << std::flush;
        }
    };
}

// The export's failures and counts; `other_files` were written besides it.
int print_export_report(const wq::audio::MediaExportReport& report, std::size_t other_files,
                        const std::filesystem::path& output) {
    for (const auto& failure : report.failures) {
        std::cerr << std::format("error: {}.wem: {}\n", failure.id, failure.error);
    }
    std::cout << std::format("{} files written to {}", report.written + other_files, path_to_utf8(output));
    if (report.partial > 0) {
        std::cout << std::format(", {} only the start the bank keeps (open the .pck or .wem too)", report.partial);
    }
    if (report.missing > 0) {
        std::cout << std::format(", {} streamed from files that aren't open", report.missing);
    }
    std::cout << '\n';
    return report.failures.empty() ? 0 : 1;
}

// Every .wem of the open files, decoded into a usual format or as it is,
// named by id or by what plays it.
int export_sounds(const wq::Workspace& workspace, const Options& options) {
    wq::audio::MediaExportOptions export_options;
    export_options.folder = options.output;
    export_options.encode = encode_settings(options);
    export_options.naming = options.names ? wq::audio::MediaNaming::Readable : wq::audio::MediaNaming::Id;
    const auto jobs = wq::audio::all_media_jobs(workspace);
    const auto report = wq::audio::export_media(workspace, jobs, export_options, console_progress());
    return print_export_report(report, 0, options.output);
}

// The .wem each bank keeps, in a folder named after the bank. Of a streamed
// .wem the bank keeps only the start: the whole file is taken from an open
// .pck or .wem instead.
std::vector<wq::audio::MediaJob> kept_media_jobs(const wq::Workspace& workspace) {
    std::vector<wq::audio::MediaJob> jobs;
    for (std::size_t i = 0; i < workspace.banks().size(); ++i) {
        const std::filesystem::path folder = workspace.banks()[i].input.file.stem();
        for (const auto& location : workspace.file_media({wq::FileKind::Bank, i})) {
            jobs.push_back({folder, location.id, location.prefetch ? std::nullopt : std::optional(location)});
        }
    }
    return jobs;
}

int extract(const wq::Workspace& workspace, const Options& options) {
    if (options.output.empty()) {
        return usage();
    }
    if (!options.format.empty() || options.names) {
        return export_sounds(workspace, options);
    }
    wq::audio::MediaExportOptions export_options;
    export_options.folder = options.output;
    const auto report =
        wq::audio::export_media(workspace, kept_media_jobs(workspace), export_options, console_progress());
    // "ambient.pck/": a bank of the same name has the folder "ambient/".
    std::size_t package_files = 0;
    for (const auto& package : workspace.packages()) {
        package_files += package.package->extract(options.output / package.input.file.filename());
    }
    return print_export_report(report, package_files, options.output);
}

std::string miss_text(const wq::FileMiss& miss) {
    const auto ids = [&miss] {
        std::string text;
        for (const auto id : miss.candidates) {
            text += std::format("{}{}.wem", text.empty() ? "" : ", ", id);
        }
        return text;
    };
    switch (miss.reason) {
        case wq::MissReason::UnknownId: return "no bank or package has this id";
        case wq::MissReason::NotLoaded:
            return miss.name.empty() ? "its .wem isn't loaded (load its .pck or .wem)"
                                     : std::format("{}: its .wem isn't loaded", miss.name);
        case wq::MissReason::UnknownName: return "no id, event or sound of this name";
        case wq::MissReason::SeveralMedia:
            return std::format("{} plays several .wem: {} (--every-wem replaces all)", miss.name, ids());
        case wq::MissReason::SeveralFiles: return std::format("another file replaces {} too", ids());
    }
    return {};
}

std::string match_text(const wq::FileMatch& match) {
    switch (match.kind) {
        case wq::MatchKind::Id: return std::format("{}.wem", match.id);
        case wq::MatchKind::Event: return std::format("{}.wem (event {})", match.id, match.name);
        case wq::MatchKind::Object: return std::format("{}.wem (sound {})", match.id, match.name);
    }
    return {};
}

// "sfx.bnk (start), sfx.pck": where the copies of a .wem are replaced.
std::string copies_text(const wq::Workspace& workspace, std::int64_t id) {
    std::string text;
    for (const auto& copy : workspace.locate_media(id)) {
        text += std::format("{}{}{}", text.empty() ? "" : ", ", workspace.location_name(copy),
                            copy.prefetch ? " (start)" : "");
    }
    return text;
}

int save_changes(wq::Workspace& workspace, const Options& options) {
    for (const auto& issue : workspace.check()) {
        const auto& change = workspace.changes().at(issue.change);
        const auto media = change.kind == wq::ChangeKind::Structure ? change.media : change.location.id;
        std::cerr << std::format("warning: {}.wem: {}\n", media, issue_text(issue));
    }
    wq::SaveOptions save;
    save.folder = options.output;
    const auto report = workspace.save(save);
    for (const auto& file : report.written) {
        std::cout << "written " << path_to_utf8(file) << '\n';
    }
    return report.errors.empty() ? 0 : 1;
}

// Every sound of a folder in place of the .wem it names.
int replace_folder(wq::Workspace& workspace, const Options& options) {
    const auto files = wq::audio::replacement_files(options.folder, !options.top_only);
    const auto plan = wq::match_files(workspace, files, options.every_wem);
    for (const auto& miss : plan.misses) {
        std::cerr << std::format("skipped {}: {}\n", path_to_utf8(miss.file.lexically_relative(options.folder)),
                                 miss_text(miss));
    }
    std::vector<wq::audio::ReplaceJob> jobs;
    for (const auto& match : plan.matches) {
        std::cout << std::format("{} -> {} in {}\n", path_to_utf8(match.file.lexically_relative(options.folder)),
                                 match_text(match), copies_text(workspace, match.id));
        jobs.push_back({match.file, match.id, std::nullopt});
    }
    if (jobs.empty()) {
        std::cerr << std::format("no sound of {} matches a loaded .wem\n", path_to_utf8(options.folder));
        return 1;
    }
    auto prepared = wq::audio::prepare_replacements(workspace, jobs);
    for (const auto& failure : prepared.failures) {
        std::cerr << std::format("error: {} -> {}.wem: {}\n", path_to_utf8(failure.file), failure.id, failure.error);
    }
    const auto ready = prepared.ready.size();
    workspace.replace_media(std::move(prepared.ready));
    std::cout << std::format("{} replaced, {} failed, {} skipped\n", ready, prepared.failures.size(),
                             plan.misses.size());
    const int saved = save_changes(workspace, options);
    return prepared.failures.empty() ? saved : 1;
}

int replace(wq::Workspace& workspace, const Options& options) {
    if (options.output.empty() || (options.folder.empty() && (!options.id || options.wem.empty()))) {
        return usage();
    }
    if (!options.folder.empty()) {
        return replace_folder(workspace, options);
    }
    auto data = wq::audio::replacement_wem(workspace, *options.id, wq::read_bytes(options.wem), options.wem);
    std::cout << std::format("new: {}\n", wem_text(data));
    const auto copies = workspace.replace_media(*options.id, std::move(data), options.wem);
    if (copies == 0) {
        std::cerr << std::format("{}.wem isn't in the loaded files\n", *options.id);
        return 1;
    }
    return save_changes(workspace, options);
}

// Where added sounds go: the switch, the bank or the package.
wq::Workspace::VariantOptions variant_options(const wq::Workspace& workspace, const Options& options,
                                                   const wwiser::Object& like) {
    wq::Workspace::VariantOptions result;
    result.switch_id = options.switch_id;
    if (options.stream) {
        // as the copied sound streams, or only from the package if it is kept in the bank
        result.storage = wq::storage_of(like) == wwiser::MediaStorage::Prefetch
                             ? wwiser::MediaStorage::Prefetch
                             : wwiser::MediaStorage::Streamed;
        result.package = workspace.stream_package(like);
        if (!result.package) {
            throw wwiser::Error(std::format("no package is loaded to stream {} from", *wwiser::Hierarchy::id(like)));
        }
    }
    return result;
}

void print_dropped(std::span<const wwiser::DroppedReference> dropped) {
    for (const auto& reference : dropped) {
        const bool kept = reference.fix == wwiser::ReferenceFix::Kept;
        std::cout << std::format("  {} {} ({})\n", kept ? "kept in" : "removed from", reference.object,
                                 reference.field);
    }
}

// Sounds added to a Random/Sequence, Switch or Blend container, and sounds
// removed from it.
int variant(wq::Workspace& workspace, const Options& options) {
    if (options.output.empty() || !options.container ||
        (options.add.empty() && options.remove.empty() && options.weights.empty())) {
        return usage();
    }
    const auto container = [&]() -> const wwiser::Object& {
        const auto* object = workspace.hierarchy().object(*options.container);
        if (!object || !wq::takes_sounds(*object)) {
            throw wwiser::Error(
                std::format("{} isn't a loaded Random/Sequence, Switch or Blend container", *options.container));
        }
        return *object;
    };
    for (const auto& sound : options.add) {
        const auto* like = wq::variant_template(container());
        if (!like) {
            throw wwiser::Error(std::format("{} has no sound to copy", *options.container));
        }
        const auto media = wwiser::Hierarchy::sources(*like).front().source_id;
        auto data = wq::audio::replacement_wem(workspace, media, wq::read_bytes(sound), sound);
        std::cout << std::format("{}: {}\n", path_to_utf8(sound.filename()), wem_text(data));
        const auto id =
            workspace.add_variant(container(), *like, std::move(data), sound, variant_options(workspace, options, *like));
        std::cout << std::format("added sound {} (like {})\n", id, *wwiser::Hierarchy::id(*like));
    }
    for (const auto id : options.remove) {
        const auto* sound = workspace.hierarchy().object(id);
        if (!sound) {
            throw wwiser::Error(std::format("{} isn't loaded", id));
        }
        if (!options.drop_references) {
            for (const auto& reference : workspace.references(id)) {
                const auto owner = wwiser::Hierarchy::id(*reference.object).value_or(0);
                if (owner != *options.container) {
                    std::cerr << std::format("warning: {} {} refers to {} ({})\n",
                                             wq::object_kind(*reference.object), owner, id,
                                             reference.field->name());
                }
            }
        }
        const auto dropped = workspace.remove_variant(container(), *sound, options.drop_references);
        std::cout << std::format("removed sound {}\n", id);
        print_dropped(dropped);
    }
    for (const auto& [sound, weight] : options.weights) {
        workspace.set_weight(container(), sound, weight);
        std::cout << std::format("weight of {}: {}\n", sound, weight);
    }
    return save_changes(workspace, options);
}

// The .wem a sound would become, to listen to it or compare it.
int encode(const wq::Workspace& workspace, const Options& options) {
    if (!options.id || options.wem.empty()) {
        return usage();
    }
    const auto data = wq::audio::replacement_wem(workspace, *options.id, wq::read_bytes(options.wem), options.wem);
    const auto output =
        options.output.empty() ? std::filesystem::path(std::format("{}.wem", *options.id)) : options.output;
    wq::write_bytes(output, data);
    std::cout << std::format("written {}: {}\n", path_to_utf8(output), wem_text(data));
    return 0;
}

int dump(const wq::Workspace& workspace, const Options& options) {
    const auto output = options.output.empty() ? std::filesystem::path("banks.xml") : options.output;
    wwiser::write_xml_file(workspace.roots(), output);
    std::cout << "written " << path_to_utf8(output) << '\n';
    return 0;
}

// The whole copy of the .wem if one is loaded, decoded with vgmstream.
int wav(const wq::Workspace& workspace, const Options& options) {
    if (!options.id) {
        return usage();
    }
    const auto copy = workspace.preferred_copy(*options.id);
    if (!copy) {
        std::cerr << std::format("{}.wem isn't in the loaded files\n", *options.id);
        return 1;
    }
    if (copy->prefetch) {
        std::cerr << "warning: the bank keeps only the start of this .wem: load the .pck or .wem with the rest\n";
    }
    wq::audio::Decoder decoder(workspace.media_bytes(*copy), std::format("{}.wem", *options.id));
    const auto& format = decoder.format();
    std::cout << std::format("{}: {}, {} ch, {} Hz, {:.2f} s\n", workspace.location_name(*copy), format.codec,
                             format.channels, format.sample_rate, format.seconds());
    const auto output =
        options.output.empty() ? std::filesystem::path(std::format("{}.wav", *options.id)) : options.output;
    wq::write_bytes(output, wq::audio::decode_to_wav(decoder));
    std::cout << "written " << path_to_utf8(output) << '\n';
    return 0;
}

// A project with the objects of the banks and their audio as WAV.
int project(const wq::Workspace& workspace, const Options& options) {
    if (options.output.empty()) {
        return usage();
    }
    wq::project::ProjectExportOptions export_options;
    export_options.folder = options.output;
    if (!options.wwise.empty()) {
        const auto version = wq::project::project_version(options.wwise);
        if (!version) {
            std::string known;
            for (const auto supported : wq::project::project_versions()) {
                known += std::format("{}{}", known.empty() ? "" : ", ", wq::project::version_name(supported));
            }
            std::cerr << std::format("error: a Wwise {} project can't be written; versions: {}\n", options.wwise, known);
            return 1;
        }
        export_options.version = *version;
    }
    const auto report = wq::project::export_project(
        workspace, export_options, [](std::string_view stage, std::size_t done, std::size_t total) {
            if (total > 1 && done % 500 == 0) {
                std::cout << std::format("{} {}/{}\n", stage, done, total);
            }
        });
    std::cout << std::format(
        "written {}\n  work units {}, sounds {}, containers {}, events {} ({} actions), dialogue events {}, busses {}, "
        "attenuations {}\n"
        "  game parameters {}, RTPC curves {}, blend tracks {}, by state {}, effects {}, ducks {}, modulators {}, "
        "3D paths {}, music {}\n"
        "  state groups {}, switch groups {}, triggers {}, soundbanks {}\n"
        "  audio files {} (silent {}, only the start {}), unknown names id_xxxxxxx_<id> (same id) {}\n",
        path_to_utf8(report.project_file), report.work_units, report.sounds, report.containers, report.events,
        report.actions, report.dialogue_events, report.busses, report.attenuations, report.game_parameters,
        report.rtpcs, report.blend_tracks, report.state_objects, report.effects, report.ducks, report.modulators,
        report.paths, report.music, report.state_groups, report.switch_groups, report.triggers, report.soundbanks,
        report.audio_files, report.silent_files, report.partial_files, report.unnamed_hashed);
    for (const std::string& note : report.notes) {
        std::cout << "  - " << note << '\n';
    }
    return 0;
}

// Sound files into another format; no banks needed.
int convert(const Options& options) {
    if (options.output.empty() || options.format.empty()) {
        return usage();
    }
    const auto settings = sound_settings(options);
    const auto jobs = wq::audio::plan_inputs(options.inputs, options.output, settings.format, !options.top_only);
    if (jobs.empty()) {
        std::cerr << "no sound files\n";
        return 1;
    }
    const auto report = wq::audio::convert_files(jobs, settings, !options.skip_existing, console_progress());
    for (const auto& failure : report.failures) {
        std::cerr << std::format("error: {}: {}\n", path_to_utf8(failure.source), failure.error);
    }
    std::cout << std::format("{} converted, {} skipped (existing), {} failed, into {}\n", report.converted,
                             report.skipped, report.failures.size(), path_to_utf8(options.output));
    return report.failures.empty() ? 0 : 1;
}

int run(Options& options) {
    if (options.command == "convert") {
        return convert(options);
    }
    if (options.command == "find") {
        return find(options);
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
