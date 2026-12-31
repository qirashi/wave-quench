#include "common.h"

#include "core/files.h"
#include "core/linked_files.h"
#include "core/loader.h"
#include "core/mod_project.h"
#include "core/name_bases.h"
#include "core/strings.h"
#include "core/xorpad_apply.h"
#include "i18n/texts.h"

#include <wwiser/parser.h>
#include <wwiser/wem.h>

#include <algorithm>
#include <format>
#include <iostream>
#include <iterator>
#include <span>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace wq::cli {

using wwiser::path_to_utf8;

namespace {

std::string file_list(std::span<const wq::InputFile> files) {
    std::string list;
    for (const auto& file : files) {
        list += (list.empty() ? "" : ", ") + path_to_utf8(file.file.filename());
    }
    return list;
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

void silent_log(wwiser::LogLevel, std::string_view) {}

void append_failures(std::vector<wq::LoadFailure>* target, const wq::LoadBatch& batch) {
    if (!target) {
        return;
    }
    target->insert(target->end(), batch.failures.begin(), batch.failures.end());
}

std::pair<std::vector<wq::InputFile>, std::vector<wq::PackedBankInput>> collect_failed_xorpad_inputs(
    const wq::LoadBatch& batch, std::span<const wq::PackedBankInput> packed) {
    std::vector<wq::InputFile> failed_files;
    std::vector<wq::PackedBankInput> failed_packed;
    for (const auto& failure : batch.failures) {
        if (!failure.needs_xorpad) {
            continue;
        }
        if (!failure.packed) {
            failed_files.push_back(failure.input);
            continue;
        }
        const auto& slot = *failure.packed;
        const auto input = std::ranges::find_if(packed, [&](const wq::PackedBankInput& bank) {
            return bank.slot.package == slot.package && bank.slot.id == slot.id && bank.slot.language == slot.language;
        });
        if (input != packed.end()) {
            failed_packed.push_back(*input);
        }
    }
    return {std::move(failed_files), std::move(failed_packed)};
}

std::string format_xorpad_names(std::span<const BundledXorpad> entries) {
    std::string names;
    for (const auto& entry : entries) {
        names += (names.empty() ? "" : ", ") + entry.name;
    }
    return names;
}

}  // namespace

std::vector<std::filesystem::path> resolve_name_bases(const Options& options) {
    std::vector<std::filesystem::path> result;
    std::unordered_set<std::string> seen;
    const auto add = [&](const std::filesystem::path& path) {
        if (seen.insert(wq::file_key(path)).second) {
            result.push_back(path);
        }
    };
    for (const auto& base : options.name_bases) {
        add(base);
    }
    if (options.bundled_wqn) {
        const auto dir = options.program_folder / "WaveQuench" / "names";
        const auto bundled = wq::find_name_bases(dir);
        if (bundled.empty()) {
            std::cerr << std::format("warning: no bundled name bases found in {}\n", path_to_utf8(dir));
        } else {
            for (const auto& base : bundled) {
                add(base);
            }
        }
    }
    return result;
}

std::vector<BundledXorpad> bundled_xorpads(const std::filesystem::path& program_folder) {
    std::vector<BundledXorpad> entries;
    const auto dir = program_folder / "WaveQuench" / "xorpads";
    std::error_code error;
    if (!std::filesystem::is_directory(dir, error)) {
        return entries;
    }
    for (std::filesystem::directory_iterator it(dir, std::filesystem::directory_options::skip_permission_denied, error),
         end;
         !error && it != end; it.increment(error)) {
        std::error_code entry_error;
        if (it->is_symlink(entry_error) || !it->is_directory(entry_error)) {
            continue;
        }
        const auto key_file = it->path() / "xorpad.bin";
        if (!std::filesystem::is_regular_file(key_file, entry_error)) {
            continue;
        }
        const auto size = std::filesystem::file_size(key_file, entry_error);
        if (entry_error || size == 0) {
            continue;
        }
        entries.push_back({path_to_utf8(it->path().filename()), key_file});
    }
    std::ranges::sort(entries, [](const BundledXorpad& a, const BundledXorpad& b) {
        return wq::lowercase(a.name) < wq::lowercase(b.name);
    });
    return entries;
}

std::filesystem::path resolve_xorpad_by_name(const std::filesystem::path& program_folder, std::string_view query) {
    const auto entries = bundled_xorpads(program_folder);
    if (entries.empty()) {
        throw std::runtime_error(
            std::format("no bundled xorpads found in {}", path_to_utf8(program_folder / "WaveQuench" / "xorpads")));
    }
    const auto needle = wq::lowercase(query);
    for (const auto& entry : entries) {
        if (wq::lowercase(entry.name) == needle) {
            return entry.file;
        }
    }
    std::vector<const BundledXorpad*> matches;
    for (const auto& entry : entries) {
        if (wq::lowercase(entry.name).find(needle) != std::string::npos) {
            matches.push_back(&entry);
        }
    }
    if (matches.size() == 1) {
        return matches.front()->file;
    }
    if (matches.empty()) {
        throw std::runtime_error(
            std::format("no bundled xorpad matching '{}'; available: {}", query, format_xorpad_names(entries)));
    }
    std::string matched;
    for (const auto* entry : matches) {
        matched += (matched.empty() ? "" : ", ") + entry->name;
    }
    throw std::runtime_error(std::format("multiple bundled xorpads match '{}': {}", query, matched));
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

// The files next to the new banks with their streamed .wem: opened with
// --linked, else named in a note.
void open_linked(wq::Workspace& workspace, std::span<const std::size_t> banks, bool open,
                 std::vector<wq::LoadFailure>* load_failures) {
    const auto linked = wq::find_linked_files(workspace, banks, print_log);
    if (linked.empty()) {
        return;
    }
    if (open) {
        auto batch = wq::load_inputs(linked.inputs(), print_log, workspace.bank_options());
        append_failures(load_failures, batch);
        workspace.add(std::move(batch));
        return;
    }
    std::string files = file_list(linked.packages);
    if (!linked.media.empty()) {
        files += std::format("{}{} loose .wem", files.empty() ? "" : ", ", linked.media.size());
    }
    std::cerr << std::format(
        "note: {} of the {} .wem the open files lack lie next to the banks: {} "
        "(--linked opens them)\n",
        linked.found, linked.missing, files);
}

void choose_language(wq::Workspace& workspace, const std::string& name) {
    if (const auto id = workspace.find_voice_language(name)) {
        workspace.set_voice_language(id);
        return;
    }
    const auto languages = workspace.voice_languages();
    std::string names;
    for (const auto& language : languages) {
        names += std::format("{}{}", names.empty() ? "" : ", ", language.name);
    }
    std::cerr << std::format("note: no open file is in the language {} ({}): every language is used\n", name,
                             names.empty() ? "the files have no languages" : "they have " + names);
}

// "A_Car_Hands_SteerAngle [1660413049]  AB_Car.bnk", "... (in ambient.pck)".
std::string hit_line(const wq::EventIndex& index, std::size_t hit) {
    const auto& event = index.events()[hit];
    const auto& bank = index.banks()[event.bank];
    auto line =
        std::format("{} [{}]  {}", event.name, event.id, path_to_utf8(bank.file.lexically_relative(index.folder())));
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

wq::Workspace open_workspace(const Options& options, std::vector<wq::LoadFailure>* load_failures) {
    wq::Workspace workspace(print_log);
    if (!options.xorpad.empty()) {
        workspace.set_xorpad(read_xorpad(options.xorpad));
    } else if (!options.xorpad_name.empty()) {
        workspace.set_xorpad(read_xorpad(resolve_xorpad_by_name(options.program_folder, options.xorpad_name)));
    } else {
        std::unordered_set<std::string> checked;
        for (const auto& path : options.inputs) {
            std::error_code error;
            const auto absolute = std::filesystem::absolute(path, error);
            if (error) {
                continue;
            }
            const auto folder = std::filesystem::is_directory(absolute, error) ? absolute : absolute.parent_path();
            if (checked.insert(wq::file_key(folder)).second) {
                if (auto key = wq::find_xorpad(folder)) {
                    workspace.set_xorpad(std::move(key));
                    break;
                }
            }
        }
    }
    std::vector<wq::PackedBankRef> packed_refs;
    const auto inputs = chosen_inputs(options, packed_refs);
    auto initial_batch = load_with_xorpad(workspace, options, inputs);
    append_failures(load_failures, initial_batch);
    auto banks = workspace.add(std::move(initial_batch));
    if (const auto packed = wq::packed_inputs(workspace, packed_refs); !packed.empty()) {
        const auto before = workspace.banks().size();
        auto packed_batch = load_with_xorpad(workspace, options, {}, packed);
        append_failures(load_failures, packed_batch);
        workspace.add(std::move(packed_batch));
        for (auto i = before; i < workspace.banks().size(); ++i) {
            banks.push_back(i);
        }
    }
    open_linked(workspace, banks, options.linked, load_failures);

    wq::NameSources sources;
    sources.lists.push_back(options.program_folder / "wwnames.txt");
    sources.bases = resolve_name_bases(options);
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
            auto packed_batch = load_with_xorpad(workspace, options, {}, packed);
            append_failures(load_failures, packed_batch);
            workspace.add(std::move(packed_batch));
            const auto roots = workspace.roots();
            wq::add_names(names, std::span(roots).subspan(before), sources, print_log);
            use_names(workspace, names);
        }
    }
    if (options.language) {
        choose_language(workspace, *options.language);
    }
    return workspace;
}

std::vector<std::uint8_t> read_xorpad(const std::filesystem::path& file) {
    auto key = wq::read_bytes(file);
    if (key.empty()) {
        throw std::runtime_error(std::format("empty xorpad file: {}", path_to_utf8(file)));
    }
    return key;
}

wq::LoadBatch load_with_xorpad(wq::Workspace& workspace, const Options& options, std::span<const wq::InputFile> files,
                               std::span<const wq::PackedBankInput> packed) {
    const auto load = [&] {
        return packed.empty() ? wq::load_inputs(files, print_log, workspace.bank_options())
                              : wq::load_packed_banks(packed, print_log, workspace.bank_options());
    };
    auto batch = load();
    if ((!options.bundled_xorpad && !options.recover_xorpad) ||
        !std::ranges::any_of(batch.failures, &wq::LoadFailure::needs_xorpad)) {
        return batch;
    }
    const auto [failed_files, failed_packed] = collect_failed_xorpad_inputs(batch, packed);
    if (options.bundled_xorpad && !workspace.has_xorpad()) {
        const auto entries = bundled_xorpads(options.program_folder);
        for (const auto& entry : entries) {
            std::vector<std::uint8_t> key;
            try {
                key = wq::read_bytes(entry.file);
            } catch (const std::exception&) {
                continue;
            }
            if (wq::validate_xorpad(key) != wq::XorpadKeyError::None) {
                continue;
            }
            wwiser::ParseOptions test_options{.xorpad = key, .search_xorpad = false};
            const auto test_batch = packed.empty() ? wq::load_inputs(failed_files, silent_log, test_options)
                                                   : wq::load_packed_banks(failed_packed, silent_log, test_options);
            const bool matched_all =
                !test_batch.banks.empty() && !std::ranges::any_of(test_batch.failures, &wq::LoadFailure::needs_xorpad);
            if (matched_all) {
                std::cerr << std::format("using bundled xorpad: {}\n", entry.name);
                workspace.set_xorpad(std::move(key), false);
                return load();
            }
        }
        std::cerr << "no bundled xorpad matched the encrypted bank headers\n";
    }
    if (!options.recover_xorpad) {
        return batch;
    }
    auto candidates = wq::recover_xorpad(failed_files, failed_packed, options.bank_version);
    if (candidates.empty()) {
        std::cerr << "could not recover xorpad from the encrypted bank headers\n";
        return batch;
    }
    if (candidates.size() > 1) {
        std::cerr << "multiple plausible bank versions; choose one with --bank-version:";
        for (const auto& candidate : candidates) {
            std::cerr << ' ' << candidate.version;
        }
        std::cerr << '\n';
        return batch;
    }
    std::cerr << std::format("trying a recovered BKHD key for bank version {}\n", candidates.front().version);
    workspace.set_xorpad(std::move(candidates.front().key), true);
    return load();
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
    using i18n::Language;
    using i18n::Text;
    switch (issue.kind) {
        case wq::IssueKind::RemovedObjectReferenced:
            return i18n::format(Language::English, Text::ChangesRemovedObjectReferenced, issue.owner, issue.field,
                                issue.found);
        case wq::IssueKind::RemovedMediaReferenced:
            return i18n::format(Language::English, Text::ChangesRemovedMediaReferenced, issue.owner, issue.media);
        case wq::IssueKind::ObjectReferenceUnresolved:
            return i18n::format(Language::English, Text::ChangesObjectReferenceUnresolved, issue.owner, issue.field,
                                issue.found);
        case wq::IssueKind::UnusedMedia:
            return i18n::format(Language::English, Text::ChangesUnusedMedia, issue.media, issue.owner);
        case wq::IssueKind::NotWem: return "the new file isn't a RIFF .wem";
        case wq::IssueKind::CodecChanged:
            return std::format("codec {} instead of {}, its sources in the banks are switched to it",
                               issue.after->codec(), issue.before->codec());
        case wq::IssueKind::ChannelsChanged:
            return std::format("{} channels instead of {}", issue.after->channels, issue.before->channels);
        case wq::IssueKind::SampleRateChanged:
            return std::format("{} Hz instead of {}", issue.after->sample_rate, issue.before->sample_rate);
        case wq::IssueKind::StreamedPartMissing:
            return "the bank keeps only the start of this .wem: load the .pck or .wem with the rest too";
        case wq::IssueKind::FirstStreamedInBank:
            return "the first streamed sound of its bank: a game that opens packages by SoundbanksInfo "
                   "may not open one for this bank, keep the sound in the bank if it stays silent";
        case wq::IssueKind::UnknownValue:
            return "the field's list of values doesn't name the new value (it named the old one): "
                   "the game may not know it";
        case wq::IssueKind::MediaEntryBroken:
            return std::format("the DIDX entry of {}.wem (offset {}, size {}) isn't a whole .wem inside DATA",
                               issue.media, issue.found, issue.expected);
        case wq::IssueKind::SourceMediaMissing:
            return std::format(
                "no open bank or file has {}.wem: the sound is silent unless another bank of the game has it",
                issue.media);
        case wq::IssueKind::SourceSizeMismatch:
            return std::format("the source keeps {} bytes as the size of {}.wem, the .wem has {}", issue.found,
                               issue.media, issue.expected);
        case wq::IssueKind::SourceCodecMismatch:
            return std::format("the source names codec 0x{:08x}, {}.wem has {}", issue.found, issue.media,
                               issue.after ? issue.after->codec() : std::string_view{});
        case wq::IssueKind::StreamedSizeOutside:
            return std::format(
                "the streamed source keeps {} as the size of {}.wem; it must be from its header ({}) "
                "to the file size ({})",
                issue.found, issue.media, issue.after ? issue.after->data_offset : 0, issue.expected);
        case wq::IssueKind::PrefetchStartMismatch:
            return std::format("the start of {}.wem in the bank isn't the start of its streamed file", issue.media);
    }
    return {};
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
    if (!options.like.empty()) {
        if (*format != wq::audio::SoundFormat::Wem) {
            throw std::invalid_argument("--like is for --format wem");
        }
        settings.wem_like = read_bytes(options.like);
    }
    wq::audio::validate(settings);
    return settings;
}

// Prints "done/total" now and then on one line.
wq::audio::ConvertProgress console_progress() {
    return [](std::size_t done, std::size_t total) {
        if (done == total || done % 50 == 0) {
            std::cerr << std::format("\r{}/{}", done, total) << (done == total ? "\n" : "") << std::flush;
        }
    };
}

int save_changes(wq::Workspace& workspace, const Options& options, std::optional<wq::SaveOptions> save_override) {
    bool has_errors = false;
    for (const auto& issue : workspace.check()) {
        const bool err = wq::is_error(issue.kind);
        has_errors |= err;
        if (issue.kind == wq::IssueKind::RemovedObjectReferenced ||
            issue.kind == wq::IssueKind::RemovedMediaReferenced ||
            issue.kind == wq::IssueKind::ObjectReferenceUnresolved || issue.kind == wq::IssueKind::UnusedMedia) {
            std::cerr << std::format("{}: {}\n", err ? "error" : "warning", issue_text(issue));
            continue;
        }
        const auto& change = workspace.changes().at(issue.change);
        const auto media = change.kind == wq::ChangeKind::Structure ? change.media : change.location.id;
        auto subject = change.kind == wq::ChangeKind::Field ? std::format("{} {}", change.owner, change.field_name)
                                                            : std::format("{}.wem", media);
        if (!issue.owner.empty() && issue.owner != change.owner) {
            subject += std::format(" ({})", issue.owner);  // the source checked
        }
        std::cerr << std::format("{}: {}: {}\n", err ? "error" : "warning", subject, issue_text(issue));
    }
    if (has_errors) {
        std::cerr << "error: export stopped because the changes would produce broken files\n";
        return 1;
    }
    wq::SaveOptions save = save_override.value_or(wq::SaveOptions{});
    if (!save_override) {
        save.folder = options.output;
        save.bank_header = options.bank_header;
    }
    const auto report = workspace.save(save);
    for (const auto& file : report.written) {
        std::cout << "written " << path_to_utf8(file) << '\n';
    }
    if (!options.save_project.empty()) {
        wq::ProjectSource source;
        if (!options.event && options.inputs.size() == 1 && std::filesystem::is_directory(options.inputs.front())) {
            source.whole_folder = true;
            source.game_folder = std::filesystem::absolute(options.inputs.front()).lexically_normal();
        } else {
            source.game_folder = std::filesystem::absolute(wq::common_folder(workspace)).lexically_normal();
        }
        source.export_options = save;
        source.export_options.folder = std::filesystem::absolute(save.folder).lexically_normal();
        source.voice_language = options.language.value_or("");
        std::vector<std::filesystem::path> missing;
        wq::save_mod_project(workspace, source, std::filesystem::absolute(options.save_project).lexically_normal(),
                             missing);
        for (const auto& sound : missing) {
            std::cerr << "warning: " << path_to_utf8(sound) << ": not found, its .wem is kept without it\n";
        }
        std::cout << "written " << path_to_utf8(options.save_project) << '\n';
    }
    return report.errors.empty() ? 0 : 1;
}

}  // namespace wq::cli
