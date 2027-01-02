#include "options.h"

#include <wwiser/parser.h>

#include <charconv>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace wq::cli {

using wwiser::path_to_utf8;

int usage() {
    std::cerr
        << "usage:\n"
           "  " WAVEQUENCH_CLI_NAME
           " fnv <names...>\n"
           "  " WAVEQUENCH_CLI_NAME
           " fnv --id <DEC or HEX> [--prefix <text>] [--suffix <text>]\n"
           "                 [--min-length 0..12] [--max-length 0..12] [--alphabet <chars>]\n"
           "                 [--no-heuristic] [--wqn <file>] [--bases-only]\n"
           "  " WAVEQUENCH_CLI_NAME
           " property <files...> --id <object> [--list [--verbose] | --get Name | --set Name=Value | --add "
           "Name=Value | --range Name=Min:Max | --reset Name | --remove Name] [-o <folder>]\n"
           "  " WAVEQUENCH_CLI_NAME
           " rtpc|state <files...> --id <object> --list\n"
           "  " WAVEQUENCH_CLI_NAME
           " info    <files...>\n"
           "  " WAVEQUENCH_CLI_NAME
           " events  <files...>\n"
           "  " WAVEQUENCH_CLI_NAME
           " search  <files...> (--loop | --bus <id-or-name> [--inherited] | --storage bank|prefetch|streamed |\n"
           "                 --property <Name> [--eq <v> | --ne <v> | --gt <v> | --lt <v> | --any])\n"
           "  " WAVEQUENCH_CLI_NAME
           " check   <files...> [--linked] [--packed-banks]\n"
           "  " WAVEQUENCH_CLI_NAME
           " refs    <files...> --id <id>\n"
           "  " WAVEQUENCH_CLI_NAME
           " check-streamed <banks, packages or folders...> [--linked]\n"
           "                 Compare loaded HIRC and external WEM with ReferencedStreamedFiles.\n"
           "                 Exit 2 if the comparison finds discrepancies.\n"
           "  " WAVEQUENCH_CLI_NAME
           " merge-report-names [--media] <reports.json/xml...> -o <new.wqn>\n"
           "  " WAVEQUENCH_CLI_NAME
           " find    <folders...> --event <text>   (banks by SoundbanksInfo, not loaded)\n"
           "  " WAVEQUENCH_CLI_NAME
           " extract <files...> -o <folder> [--id <wem id>]... [--object <object id>]...\n"
           "                 [--format wem|wav|flac|ogg|mp3] [--names] [--source-paths]\n"
           "                 [encoding]   (--format wem: the .wem as it is)\n"
           "  " WAVEQUENCH_CLI_NAME
           " replace <files...> --id <wem id> --wem <file> -o <folder>\n"
           "  " WAVEQUENCH_CLI_NAME
           " replace <files...> --folder <sounds> -o <folder> [--top-only] [--every-wem]\n"
           "  " WAVEQUENCH_CLI_NAME
           " variant <files...> --container <id> [--add <sound>]... [--remove <sound id>]...\n"
           "                 [--weight <sound id>=<weight>]... [--move <child id>]...\n"
           "                 [--move-switch <child id>=<from>:<to>]... -o <folder> [--switch <id>] [--stream]\n"
           "                 [--drop-references] [--remove-unused-media <wem id>]...\n"
           "                 (sounds of a Random/Sequence, Switch or Blend container, or --move into an actor-mixer)\n"
           "  " WAVEQUENCH_CLI_NAME
           " encode  <files...> --id <wem id> --wem <sound> [-o <file.wem>]\n"
           "  " WAVEQUENCH_CLI_NAME
           " dump    <files...> -o <file.xml>\n"
           "  " WAVEQUENCH_CLI_NAME
           " wav     <files...> --id <wem id> [-o <file.wav>]\n"
           "  " WAVEQUENCH_CLI_NAME
           " project <files...> -o <folder> [--wwise 2019.2|2021.1|2023.1|2024.1|2025.1] [--no-audio]\n"
           "                 [--originals <existing folder> | --source-paths] [--object-paths]\n"
           "  " WAVEQUENCH_CLI_NAME
           " project <files...> --extract-originals --originals <existing folder>\n"
           "  " WAVEQUENCH_CLI_NAME
           " apply   <file.wqmod> [-o <folder>] [--allow-partial]   (a mod project applied and exported)\n"
           "  " WAVEQUENCH_CLI_NAME
           " convert <sounds or folders...> -o <folder> --format wav|flac|ogg|wem|mp3\n"
           "                 [encoding] [--top-only] [--skip-existing] [--like <file.wem>]\n"
           "  " WAVEQUENCH_CLI_NAME
           " xorpad  <banks or folders...> [--xorpad <file> | --xorpad-name <name>] [--encrypt|--decrypt]\n"
           "                 [-o <folder>] [--top-only] [--backup]\n"
           "  " WAVEQUENCH_CLI_NAME
           " xorpad  <banks, packages or folders...> --recover -o <xorpad.bin>\n"
           "                 [--bank-version <number>] [--packed-banks]\n"
           "  " WAVEQUENCH_CLI_NAME
           " xorpad  --list\n"
           "files are .bnk, .pck, <id>.wem or folders with them; a --wem that isn't\n"
           "a .wem (wav, ogg, flac, mp3...) is encoded like the original\n"
           "encoding: --bits 16|24|32 (WAV; FLAC 16|24), --quality -1..10 (Ogg, default 6),\n"
           "          --quality 0..10 (.wem, whole, as in Wwise; default 7),\n"
           "          --bitrate <kbps> (MP3 constant, up to 320) or --vbr 0..9 (MP3 variable,\n"
           "          0 best, default 2), --rate <Hz>, --channels <n>; without them the source's\n"
           "convert --format wem: a new Wwise Vorbis .wem, mono or stereo, 8000-48000 Hz;\n"
           "          --like: each encoded like that .wem (its codec, rate and channels)\n"
           "xorpad: encrypt (default) or decrypt BKHD headers of .bnk files; without -o edits files in place\n"
           "          (--backup writes a .bak copy once before in-place edits; banks already in the target state "
           "are skipped)\n"
           "merge-report-names --media: write WAV paths by media ID in a v2 .wqn database\n"
           "extract --names: files \"<source, sound or event name> [<id>]\" instead of \"<id>\"\n"
           "extract --source-paths: place files in the original .wav subfolders from SoundbanksInfo\n"
           "replace --folder: \"<id>\", \"<name> [<id>]\", \"<event>\", \"<sound>\" or \"<source .wav>\"\n"
           "          find their .wem;\n"
           "          --every-wem: a name of several .wem (variations) replaces all of them\n"
           "variant --switch: the switch that plays the added sounds (Switch containers);\n"
           "          --stream: their .wem in the package of the copied sound (its start\n"
           "          also in the bank if the copied sound keeps one there);\n"
           "          --drop-references: removed sounds leave actions, events and other lists;\n"
           "          --weight: the share of plays of a sound in Random mode, 0.001..100 as in Wwise\n"
           "--wqn <file.wqn>: a name base (may repeat), e.g. WaveQuench/names/blitz_events.wqn\n"
           "--bundled-wqn: also load bundled .wqn bases from WaveQuench/names/ next to the executable\n"
           "--xorpad <file>: use this shared bank-header key\n"
           "--xorpad-name <text>: use a bundled key from WaveQuench/xorpads/ matching <text>\n"
           "--bundled-xorpad: try bundled keys from WaveQuench/xorpads/ when opening encrypted banks\n"
           "--recover-xorpad: try recovering a BKHD key from an encrypted bank\n"
           "--bank-version <number>: restrict --recover-xorpad to this Wwise bank version\n"
           "--bank-header keep|encrypt|plain: how saved bank headers are written (default: encrypt with a key, "
           "else keep)\n"
           "--packed-banks: also the banks a .pck keeps without a .bnk of their own; a change\n"
           "          of such a bank is saved into its .pck\n"
           "--linked: also the .pck and <id>.wem next to the banks (in their folder and one up)\n"
           "          that hold the .wem the banks stream or play from outside them\n"
           "replace --other-banks: also the banks next to the open ones (in their folder and one up)\n"
           "          that keep or play the replaced .wem; without it a note names them\n"
           "--save-project <file.wqmod>: replace, variant and property also save the changes as a mod project\n"
           "project --no-audio: keep the Wwise project and source references, skip writing WAV files\n"
           "--event <text>: of the folders, only the banks with an event whose name has the text\n"
           "          (or whose id it is), found in the SoundbanksInfo reports (.json, else .xml)\n"
           "--language <name-or-id>: of a voice in several languages, the copy of that one (\"ru\")\n"
           "          is read and replaced, as the game has the banks of one language;\n"
           "          without it every language is replaced\n";
    return 2;
}

namespace {

std::optional<std::int64_t> parse_id(const std::string& text) {
    std::uint32_t id = 0;
    const bool hex = text.starts_with("0x") || text.starts_with("0X");
    const auto [end, error] =
        std::from_chars(text.data() + (hex ? 2 : 0), text.data() + text.size(), id, hex ? 16 : 10);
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

// "4003=111:222": a child moved from switch 111 to switch 222 (0: unassigned).
std::optional<Options::SwitchMove> parse_switch_move(const std::string& text) {
    const auto equals = text.find('=');
    if (equals == std::string::npos) {
        return std::nullopt;
    }
    const auto colon = text.find(':', equals + 1);
    if (colon == std::string::npos) {
        return std::nullopt;
    }
    const auto child = parse_id(text.substr(0, equals));
    const auto from = parse_id(text.substr(equals + 1, colon - equals - 1));
    const auto to = parse_id(text.substr(colon + 1));
    if (!child || !from || !to) {
        return std::nullopt;
    }
    return Options::SwitchMove{*child, *from, *to};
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

std::optional<wq::HeaderMode> parse_header_mode(std::string_view text) {
    if (text == "keep") {
        return wq::HeaderMode::Keep;
    }
    if (text == "encrypt") {
        return wq::HeaderMode::Encrypt;
    }
    if (text == "plain") {
        return wq::HeaderMode::Plain;
    }
    return std::nullopt;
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

}  // namespace

std::optional<Options> parse_arguments(const std::vector<std::filesystem::path>& args) {
    if (args.empty()) {
        return std::nullopt;
    }
    Options options;
    options.command = path_to_utf8(args[0]);
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string arg = path_to_utf8(args[i]);
        const bool has_value = i + 1 < args.size();
        if (options.command == "fnv" && (arg == "--prefix" || arg == "--suffix" || arg == "--alphabet") && has_value) {
            auto& field = arg == "--prefix"   ? options.fnv_prefix
                          : arg == "--suffix" ? options.fnv_suffix
                                              : options.fnv_alphabet;
            field = path_to_utf8(args[++i]);
        } else if (options.command == "fnv" && (arg == "--min-length" || arg == "--max-length") && has_value) {
            const auto value = parse_number<int>(path_to_utf8(args[++i]));
            if (!value)
                return std::nullopt;
            (arg == "--min-length" ? options.fnv_min : options.fnv_max) = *value;
        } else if (options.command == "fnv" && arg == "--no-heuristic") {
            options.fnv_no_heuristic = true;
        } else if (options.command == "fnv" && arg == "--bases-only") {
            options.fnv_bases_only = true;
        } else if (arg == "--list") {
            options.list = true;
        } else if (arg == "--verbose" && options.command == "property") {
            options.verbose = true;
        } else if (arg == "--get" && options.command == "property" && has_value) {
            options.gets.push_back(path_to_utf8(args[++i]));
        } else if (arg == "--dry-run") {
            options.dry_run = true;
        } else if (options.command == "property" && has_value &&
                   (arg == "--set" || arg == "--add" || arg == "--range" || arg == "--reset" || arg == "--remove")) {
            options.property_edits.emplace_back(arg, path_to_utf8(args[++i]));
        } else if (arg == "--set") {
            return std::nullopt;
        } else if (options.command == "search" &&
                   (arg == "--loop" || arg == "--bus" || arg == "--storage" || arg == "--property")) {
            if (options.search_kind) {
                return std::nullopt;
            }
            if (arg == "--loop") {
                options.search_kind = wq::SearchKind::Loop;
            } else {
                if (!has_value) {
                    return std::nullopt;
                }
                options.search_kind = arg == "--bus"       ? wq::SearchKind::Bus
                                      : arg == "--storage" ? wq::SearchKind::Storage
                                                           : wq::SearchKind::Property;
                options.search_target = path_to_utf8(args[++i]);
            }
        } else if (options.command == "search" && arg == "--inherited") {
            options.search_inherited = true;
        } else if (options.command == "search" &&
                   (arg == "--eq" || arg == "--ne" || arg == "--gt" || arg == "--lt" || arg == "--any")) {
            if (options.search_compare) {
                return std::nullopt;
            }
            if (arg == "--any") {
                options.search_compare = wq::Compare::Any;
            } else {
                if (!has_value) {
                    return std::nullopt;
                }
                options.search_compare = arg == "--eq"   ? wq::Compare::Equal
                                         : arg == "--ne" ? wq::Compare::NotEqual
                                         : arg == "--gt" ? wq::Compare::Greater
                                                         : wq::Compare::Less;
                options.search_value = path_to_utf8(args[++i]);
            }
        } else if (arg == "-o" && has_value) {
            options.output = args[++i];
        } else if (arg == "--wem" && has_value) {
            options.wem = args[++i];
        } else if (arg == "--xorpad") {
            if (!has_value || path_to_utf8(args[i + 1]).starts_with("--")) {
                return std::nullopt;
            }
            options.xorpad = args[++i];
        } else if (arg == "--xorpad-name") {
            if (!has_value || path_to_utf8(args[i + 1]).starts_with("--")) {
                return std::nullopt;
            }
            options.xorpad_name = path_to_utf8(args[++i]);
        } else if (arg == "--bundled-xorpad") {
            options.bundled_xorpad = true;
        } else if (arg == "--recover-xorpad") {
            if (options.command == "xorpad") {
                options.xorpad_recover = true;
            } else {
                options.recover_xorpad = true;
            }
        } else if (arg == "--recover") {
            if (options.command != "xorpad") {
                return std::nullopt;
            }
            options.xorpad_recover = true;
        } else if (arg == "--bank-version") {
            if (!has_value) {
                return std::nullopt;
            }
            options.bank_version = parse_number<std::uint32_t>(path_to_utf8(args[++i]));
            if (!options.bank_version || *options.bank_version == 0) {
                return std::nullopt;
            }
        } else if (arg == "--bank-header") {
            if (!has_value) {
                return std::nullopt;
            }
            options.bank_header = parse_header_mode(path_to_utf8(args[++i]));
            if (!options.bank_header) {
                return std::nullopt;
            }
        } else if (arg == "--id" && has_value) {
            const auto id = parse_id(path_to_utf8(args[++i]));
            if (!id) {
                return std::nullopt;
            }
            if (options.command == "extract") {
                options.extract_ids.push_back(*id);
            } else {
                options.id = *id;
            }
        } else if (arg == "--object" && options.command == "extract" && has_value) {
            const auto id = parse_id(path_to_utf8(args[++i]));
            if (!id) {
                return std::nullopt;
            }
            options.extract_objects.push_back(*id);
        } else if (arg == "--move" && options.command == "variant" && has_value) {
            const auto id = parse_id(path_to_utf8(args[++i]));
            if (!id) {
                return std::nullopt;
            }
            options.move_children.push_back(*id);
        } else if (arg == "--move-switch" && options.command == "variant" && has_value) {
            const auto move = parse_switch_move(path_to_utf8(args[++i]));
            if (!move) {
                return std::nullopt;
            }
            options.move_switches.push_back(*move);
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
        } else if ((arg == "--remove" || arg == "--remove-unused-media") && has_value) {
            const auto id = parse_id(path_to_utf8(args[++i]));
            if (!id) {
                return std::nullopt;
            }
            (arg == "--remove" ? options.remove : options.remove_unused_media).push_back(*id);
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
        } else if (arg == "--like" && has_value) {
            options.like = args[++i];
        } else if ((arg == "--bits" || arg == "--quality" || arg == "--bitrate" || arg == "--vbr" || arg == "--rate" ||
                    arg == "--channels") &&
                   has_value) {
            if (!parse_number_option(arg, path_to_utf8(args[++i]), options)) {
                return std::nullopt;
            }
        } else if (arg == "--wqn" && has_value) {
            options.name_bases.push_back(args[++i]);
        } else if (arg == "--bundled-wqn") {
            options.bundled_wqn = true;
        } else if (arg == "--save-project" && has_value) {
            options.save_project = args[++i];
        } else if (arg == "--wwise" && has_value) {
            options.wwise = path_to_utf8(args[++i]);
        } else if (arg == "--no-audio") {
            if (options.command != "project") {
                return std::nullopt;
            }
            options.no_audio = true;
        } else if (arg == "--object-paths") {
            if (options.command != "project") {
                return std::nullopt;
            }
            options.object_paths = true;
        } else if (arg == "--source-paths") {
            if (options.command != "project" && options.command != "extract") {
                return std::nullopt;
            }
            options.source_paths = true;
        } else if (arg == "--originals" || arg == "--extract-originals") {
            if (options.command != "project") {
                return std::nullopt;
            }
            if (arg == "--originals") {
                if (!has_value || path_to_utf8(args[i + 1]).starts_with("--")) {
                    return std::nullopt;
                }
                options.originals = args[++i];
            } else {
                options.extract_originals = true;
            }
        } else if (arg == "--packed-banks") {
            options.packed_banks = true;
        } else if (arg == "--linked") {
            options.linked = true;
        } else if (arg == "--other-banks") {
            options.other_banks = true;
        } else if (arg == "--allow-partial") {
            options.allow_partial = true;
        } else if (arg == "--event" && has_value) {
            options.event = path_to_utf8(args[++i]);
        } else if (arg == "--language" && has_value) {
            options.language = path_to_utf8(args[++i]);
        } else if (arg == "--media" && options.command == "merge-report-names") {
            options.media = true;
        } else if (arg == "--names") {
            options.names = true;
        } else if (arg == "--top-only") {
            options.top_only = true;
        } else if (arg == "--skip-existing") {
            options.skip_existing = true;
        } else if (arg == "--encrypt") {
            if (options.command != "xorpad" || options.xorpad_action == wq::XorpadAction::Decrypt) {
                return std::nullopt;
            }
            options.xorpad_action = wq::XorpadAction::Encrypt;
        } else if (arg == "--decrypt") {
            if (options.command != "xorpad" || options.xorpad_action == wq::XorpadAction::Encrypt) {
                return std::nullopt;
            }
            options.xorpad_action = wq::XorpadAction::Decrypt;
        } else if (arg == "--backup") {
            if (options.command != "xorpad") {
                return std::nullopt;
            }
            options.backup = true;
        } else {
            options.inputs.push_back(args[i]);
        }
    }
    const int xorpad_selectors =
        (!options.xorpad.empty() ? 1 : 0) + (!options.xorpad_name.empty() ? 1 : 0) + (options.bundled_xorpad ? 1 : 0);
    if (xorpad_selectors > 1) {
        return std::nullopt;
    }
    if (options.recover_xorpad && (!options.xorpad.empty() || !options.xorpad_name.empty())) {
        return std::nullopt;
    }
    if (options.command == "xorpad") {
        if (options.xorpad_recover &&
            (options.xorpad_action || options.backup || xorpad_selectors > 0 || options.list)) {
            return std::nullopt;
        }
        if (options.list && (options.xorpad_action || options.backup || xorpad_selectors > 0 ||
                             !options.output.empty() || !options.inputs.empty())) {
            return std::nullopt;
        }
    }
    if (options.command == "search") {
        if (!options.search_kind || (options.search_inherited && *options.search_kind != wq::SearchKind::Bus) ||
            (options.search_compare && *options.search_kind != wq::SearchKind::Property)) {
            return std::nullopt;
        }
    }
    const bool allow_empty_inputs =
        (options.command == "fnv" && options.id) || (options.command == "xorpad" && options.list);
    if ((options.inputs.empty() && !allow_empty_inputs) ||
        (options.bank_version && !(options.recover_xorpad || options.xorpad_recover))) {
        return std::nullopt;
    }
    return options;
}

}  // namespace wq::cli
