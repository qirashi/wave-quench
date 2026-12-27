// wave-quench-cli wav: a .wem decoded to WAV.

#include "commands.h"

#include "core/files.h"

#include "audio/decoder.h"

#include <wwiser/parser.h>

#include <filesystem>
#include <format>
#include <iostream>

namespace wq::cli {

using wwiser::path_to_utf8;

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

}  // namespace wq::cli
