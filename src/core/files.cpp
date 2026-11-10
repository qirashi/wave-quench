#include "core/files.h"

#include <wwiser/parser.h>

#include <fstream>
#include <iterator>
#include <stdexcept>

namespace wq {

std::vector<std::uint8_t> read_bytes(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        throw std::runtime_error("can't open " + wwiser::path_to_utf8(file));
    }
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void write_bytes(const std::filesystem::path& file, std::span<const std::uint8_t> data) {
    if (file.has_parent_path()) {
        std::filesystem::create_directories(file.parent_path());
    }
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    if (!out) {
        throw std::runtime_error("can't write " + wwiser::path_to_utf8(file));
    }
}

}  // namespace wq
