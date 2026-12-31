#pragma once

#include "core/changes.h"
#include "core/object_search.h"
#include "core/xorpad_apply.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace wq::cli {

// The command and its options, as the command line gives them.
struct Options {
    std::string command;
    bool list = false;
    bool verbose = false;
    std::vector<std::string> gets;
    bool dry_run = false;
    std::vector<std::pair<std::string, std::string>> property_edits;
    std::string fnv_prefix;
    std::string fnv_suffix;
    std::string fnv_alphabet = "abcdefghijklmnopqrstuvwxyz0123456789_";
    int fnv_min = 1;
    int fnv_max = 8;
    bool fnv_no_heuristic = false;
    bool fnv_bases_only = false;
    std::vector<std::filesystem::path> inputs;
    std::filesystem::path output;
    std::filesystem::path wem;
    std::filesystem::path xorpad;
    std::string xorpad_name;      // --xorpad-name <text>
    bool bundled_xorpad = false;  // --bundled-xorpad
    bool recover_xorpad = false;
    std::optional<std::uint32_t> bank_version;      // restrict recovery to this BKHD version
    std::optional<wq::HeaderMode> bank_header;      // --bank-header keep|encrypt|plain
    std::optional<wq::XorpadAction> xorpad_action;  // xorpad: --encrypt / --decrypt (default Encrypt)
    bool xorpad_recover = false;                    // xorpad: --recover
    bool backup = false;                            // xorpad: --backup (.bak before in-place edits)
    std::filesystem::path folder;                   // replace: sounds matched by their names
    bool every_wem = false;                         // replace --folder: a name of several .wem replaces all
    std::optional<std::int64_t> id;
    // search
    std::optional<wq::SearchKind> search_kind;
    std::string search_target;
    bool search_inherited = false;
    std::optional<wq::Compare> search_compare;
    std::optional<std::string> search_value;
    // variant: the container, sounds to add and ids of sounds to remove
    std::optional<std::int64_t> container;
    std::vector<std::filesystem::path> add;
    std::vector<std::int64_t> remove;
    std::vector<std::int64_t> remove_unused_media;
    std::vector<std::pair<std::int64_t, double>> weights;  // sound id, weight as Wwise shows it
    std::vector<std::int64_t> move_children;
    struct SwitchMove {
        std::int64_t child = 0;
        std::int64_t from = 0;
        std::int64_t to = 0;
    };
    std::vector<SwitchMove> move_switches;
    std::optional<std::int64_t> switch_id;
    bool stream = false;
    bool drop_references = false;
    std::filesystem::path program_folder;
    std::vector<std::filesystem::path> name_bases;  // --wqn
    bool bundled_wqn = false;                       // --bundled-wqn
    bool packed_banks = false;                      // the banks kept only in the packages too
    bool linked = false;                            // the files with the streamed .wem of the banks too
    bool other_banks = false;                       // replace: the banks next to them with the .wem too
    bool allow_partial = false;                     // apply: write output even if some records were skipped
    std::optional<std::string> event;               // only the banks with such an event
    std::optional<std::string> language;            // the voice language (Workspace::voice_language)
    std::string wwise;                              // project: the version of Wwise
    bool no_audio = false;                          // project: skip writing WAV files
    bool object_paths = false;                      // project: keep folders from ObjectPath
    bool source_paths = false;                      // project: keep WAV paths from report JSON
    std::filesystem::path originals;                // project: use an existing Originals folder
    bool extract_originals = false;                 // project: write only the WAV files
    std::filesystem::path save_project;             // --save-project: the changes as a mod project too
    // extract and convert
    std::vector<std::int64_t> extract_ids;
    std::vector<std::int64_t> extract_objects;
    std::string format;  // "wem" or a sound format
    bool names = false;
    bool media = false;
    bool top_only = false;
    bool skip_existing = false;
    std::optional<int> bits;
    std::optional<float> quality;
    std::optional<int> bitrate;  // MP3: constant
    std::optional<int> vbr;      // MP3: variable, LAME's -V
    int rate = 0;
    int channels = 0;
    std::filesystem::path like;  // convert --format wem: encoded like this .wem
};

// Prints the usage; 1.
int usage();

// Nothing if an argument is wrong or missing.
std::optional<Options> parse_arguments(const std::vector<std::filesystem::path>& args);

}  // namespace wq::cli
