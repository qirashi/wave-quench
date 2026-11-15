// WaveQuenchCLI dump: the files as XML, the way wwiser dumps them.

#include "commands.h"

#include <wwiser/parser.h>
#include <wwiser/xml_dumper.h>

#include <filesystem>
#include <iostream>

namespace wq::cli {

using wwiser::path_to_utf8;

int dump(const wq::Workspace& workspace, const Options& options) {
    const auto output = options.output.empty() ? std::filesystem::path("banks.xml") : options.output;
    wwiser::write_xml_file(workspace.roots(), output);
    std::cout << "written " << path_to_utf8(output) << '\n';
    return 0;
}

}  // namespace wq::cli
