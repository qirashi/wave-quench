#include "audio/wem_decoder_memory.h"

#include "audio/bits.h"
#include "audio/wem_codebooks.h"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace wq::audio {
namespace {

constexpr std::uint32_t kCodebookSync = 0x564342;  // "BCV"
constexpr std::uint32_t kSetupPacket = 5;

constexpr std::uint32_t align4(std::uint32_t value) noexcept {
    return (value + 3u) & ~3u;
}

void skip_bits(BitReader& in, std::size_t count) {
    while (count > 0) {
        const auto chunk = static_cast<int>(std::min<std::size_t>(32, count));
        (void)in.get(chunk);
        count -= static_cast<std::size_t>(chunk);
    }
}

std::uint32_t lookup1_values(std::uint32_t entries, std::uint32_t dimensions) {
    if (dimensions == 0) {
        throw std::runtime_error("Vorbis codebook without dimensions");
    }
    const auto fits = [&](std::uint64_t r) {
        std::uint64_t power = 1;
        for (std::uint32_t i = 0; i < dimensions; ++i) {
            if (power > entries / r) {
                return false;
            }
            power *= r;
        }
        return true;
    };
    std::uint32_t r = 1;
    while (fits(r + 1)) {
        ++r;
    }
    return r;
}

std::uint32_t read_ordered_used_entries(BitReader& in, std::uint32_t entries) {
    (void)in.get(5);  // initial length - 1
    std::uint32_t read = 0;
    while (read < entries) {
        const std::uint32_t left = entries - read;
        const std::uint32_t count = in.get(bit_length(left));
        if (count > left) {
            throw std::runtime_error("Vorbis codebook with too many lengths");
        }
        read += count;
    }
    return entries;
}

std::uint32_t read_listed_used_entries(BitReader& in, std::uint32_t entries, bool sparse, int length_bits) {
    std::uint32_t used = 0;
    for (std::uint32_t i = 0; i < entries; ++i) {
        const bool is_used = !sparse || in.flag();
        if (is_used) {
            if (length_bits > 0) {
                (void)in.get(length_bits);
            }
            ++used;
        }
    }
    return used;
}

struct LookupMetrics {
    std::uint32_t q_bits = 0;
    bool q_seq = false;
    std::uint32_t quantvals = 0;
    std::uint32_t max_val = 0;
};

LookupMetrics read_lookup_metrics(BitReader& in, std::uint32_t entries, std::uint32_t dimensions,
                                  std::uint32_t lookup_type) {
    LookupMetrics metrics;
    if (lookup_type == 0) {
        return metrics;
    }
    if (lookup_type > 2) {
        throw std::runtime_error("Vorbis codebook with an unknown lookup type");
    }
    skip_bits(in, 64);  // minimum, delta
    metrics.q_bits = in.get(4) + 1;
    metrics.q_seq = in.flag();
    if (lookup_type == 1) {
        metrics.quantvals = lookup1_values(entries, dimensions);
    } else {
        const std::uint64_t total = static_cast<std::uint64_t>(entries) * static_cast<std::uint64_t>(dimensions);
        if (total > std::numeric_limits<std::uint32_t>::max()) {
            throw std::runtime_error("Vorbis codebook lookup table is too large");
        }
        metrics.quantvals = static_cast<std::uint32_t>(total);
    }
    for (std::uint32_t i = 0; i < metrics.quantvals; ++i) {
        const std::uint32_t value = in.get(static_cast<int>(metrics.q_bits));
        metrics.max_val = std::max(metrics.max_val, value);
    }
    return metrics;
}

int determine_node_bytes(std::uint32_t used, int leafwidth) noexcept {
    if (used < 2) {
        return 4;
    }
    if (leafwidth == 3) {
        leafwidth = 4;
    }
    if (bit_length(3u * used - 6u) + 1 <= leafwidth * 4) {
        return leafwidth / 2 ? leafwidth / 2 : 1;
    }
    return leafwidth;
}

std::uint32_t codebook_variable_bytes(std::uint32_t dimensions, std::uint32_t entries, std::uint32_t used_entries,
                                      std::uint32_t lookup_type, const LookupMetrics& lookup) {
    int leaf_bits = 0;
    std::uint32_t q_val_bytes = 0;
    if (lookup_type == 0) {
        leaf_bits = bit_length(entries);
    } else if (lookup_type == 1) {
        const int val_bits = lookup.max_val > 0 ? bit_length(lookup.max_val) : 1;
        if (!lookup.q_seq && static_cast<std::uint64_t>(dimensions) * static_cast<std::uint64_t>(val_bits) <= 32u) {
            leaf_bits = static_cast<int>(dimensions) * val_bits;
        } else {
            q_val_bytes = lookup.quantvals * (lookup.q_bits <= 8 ? 1u : 2u);
            const int idx_bits = lookup.quantvals > 1 ? bit_length(lookup.quantvals - 1u) : 1;
            if (static_cast<std::uint64_t>(dimensions) * static_cast<std::uint64_t>(idx_bits) <= 32u) {
                leaf_bits = static_cast<int>(dimensions) * idx_bits;
            } else {
                leaf_bits = bit_length(entries);
            }
        }
    } else if (lookup_type == 2) {
        q_val_bytes = lookup.quantvals * (lookup.q_bits <= 8 ? 1u : 2u);
        leaf_bits = bit_length(entries);
    } else {
        throw std::runtime_error("Vorbis codebook with an unknown lookup type");
    }

    const int leafwidth = std::clamp((leaf_bits + 8) / 8, 1, 4);
    const int nodeb = determine_node_bytes(used_entries, leafwidth);
    const int leafw = leafwidth > nodeb ? 2 : 1;
    std::uint32_t dec_table_bytes = 0;
    if (used_entries == 1) {
        dec_table_bytes = 4;
    } else if (used_entries >= 2) {
        dec_table_bytes =
            ((static_cast<std::uint32_t>(leafw) + 1u) * used_entries - 2u) * static_cast<std::uint32_t>(nodeb);
    }
    return align4(dec_table_bytes) + align4(q_val_bytes);
}

std::uint32_t vorbis_codebook_variable_bytes(BitReader& in) {
    if (in.get(24) != kCodebookSync) {
        throw std::runtime_error("Vorbis codebook without its sync pattern");
    }
    const std::uint32_t dimensions = in.get(16);
    const std::uint32_t entries = in.get(24);
    const std::uint32_t used =
        in.flag() ? read_ordered_used_entries(in, entries) : read_listed_used_entries(in, entries, in.flag(), 5);
    const std::uint32_t lookup_type = in.get(4);
    const LookupMetrics lookup = read_lookup_metrics(in, entries, dimensions, lookup_type);
    return codebook_variable_bytes(dimensions, entries, used, lookup_type, lookup);
}

std::uint32_t packed_codebook_variable_bytes(std::uint32_t id) {
    unsigned size = 0;
    const unsigned char* data = wavequench_wem_codebook(id, &size);
    if (!data) {
        throw std::runtime_error("Vorbis codebook " + std::to_string(id) + " isn't in the .wem library");
    }
    BitReader in({data, size});
    const std::uint32_t dimensions = in.get(4);
    const std::uint32_t entries = in.get(14);
    std::uint32_t used = 0;
    if (in.flag()) {
        used = read_ordered_used_entries(in, entries);
    } else {
        const auto length_bits = static_cast<int>(in.get(3));
        used = read_listed_used_entries(in, entries, in.flag(), length_bits);
    }
    const std::uint32_t lookup_type = in.get(1);
    const LookupMetrics lookup = read_lookup_metrics(in, entries, dimensions, lookup_type);
    return codebook_variable_bytes(dimensions, entries, used, lookup_type, lookup);
}

std::uint32_t floor_variable_bytes(BitReader& in, bool standard) {
    if (standard && in.get(16) != 1) {
        throw std::runtime_error(".wem Vorbis has only floor type 1");
    }
    const std::uint32_t partitions = in.get(5);
    std::vector<std::uint32_t> classes;
    classes.reserve(partitions);
    for (std::uint32_t i = 0; i < partitions; ++i) {
        classes.push_back(in.get(4));
    }
    const std::uint32_t class_count = classes.empty() ? 0 : *std::ranges::max_element(classes) + 1;
    std::vector<std::uint32_t> dimensions;
    dimensions.reserve(class_count);
    for (std::uint32_t i = 0; i < class_count; ++i) {
        dimensions.push_back(in.get(3) + 1);
        const std::uint32_t subclasses = in.get(2);
        if (subclasses != 0) {
            skip_bits(in, 8);  // masterbook
        }
        skip_bits(in, (std::size_t{1} << subclasses) * 8u);
    }
    skip_bits(in, 2);  // multiplier - 1
    const std::uint32_t range_bits = in.get(4);
    std::uint32_t posts = 2;
    for (const std::uint32_t partition_class : classes) {
        posts += dimensions[partition_class];
    }
    skip_bits(in, static_cast<std::size_t>(posts - 2u) * range_bits);
    return align4(class_count * 11u) + align4(partitions) + align4(posts * 2u) + align4(posts) + align4(posts - 2u) +
           align4(posts - 2u);
}

std::uint32_t residue_variable_bytes(BitReader& in, bool standard) {
    const std::uint32_t type = in.get(standard ? 16 : 2);
    if (type > 2) {
        throw std::runtime_error("Vorbis residue of an unknown type");
    }
    skip_bits(in, 72);  // begin, end, partition size - 1
    const std::uint32_t classifications = in.get(6) + 1;
    skip_bits(in, 8);  // classbook
    std::size_t stagebook_bits = 0;
    for (std::uint32_t i = 0; i < classifications; ++i) {
        const std::uint32_t low = in.get(3);
        const bool more = in.flag();
        const std::uint32_t high = more ? in.get(5) : 0;
        const std::uint32_t cascade = high * 8u + low;
        stagebook_bits += static_cast<std::size_t>(std::popcount(cascade)) * 8u;
    }
    skip_bits(in, stagebook_bits);
    return align4(classifications) + align4(classifications * 8u);
}

std::uint32_t mapping_variable_bytes(BitReader& in, int channels, bool standard) {
    if (standard && in.get(16) != 0) {
        throw std::runtime_error("Vorbis mapping of an unknown type");
    }
    const bool has_submaps = in.flag();
    const std::uint32_t submaps = has_submaps ? in.get(4) + 1 : 1;
    const bool coupled = in.flag();
    const std::uint32_t coupling_steps = coupled ? in.get(8) + 1 : 0;
    if (coupled) {
        if (channels < 2) {
            throw std::runtime_error("Vorbis coupled mapping requires at least 2 channels");
        }
        const int channel_bits = bit_length(static_cast<std::uint32_t>(channels - 1));
        skip_bits(in, static_cast<std::size_t>(coupling_steps) * 2u * static_cast<std::size_t>(channel_bits));
    }
    skip_bits(in, 2);  // reserved
    if (submaps > 1) {
        skip_bits(in, static_cast<std::size_t>(channels) * 4u);
    }
    skip_bits(in, static_cast<std::size_t>(submaps) * 24u);  // time, floor, residue
    return align4(submaps * 2u) + (coupling_steps > 0 ? align4(coupling_steps * 2u) : 0u) +
           (submaps > 1 ? align4(static_cast<std::uint32_t>(channels)) : 0u);
}

WemDecoderMemory compute_memory(std::span<const std::uint8_t> setup, int channels, bool standard) {
    if (channels <= 0) {
        throw std::runtime_error("Vorbis setup requires at least 1 channel");
    }
    BitReader in(setup);
    if (standard) {
        if (in.get(8) != kSetupPacket) {
            throw std::runtime_error("not a Vorbis setup packet");
        }
        for (const char letter : std::string_view("vorbis")) {
            if (in.get(8) != static_cast<std::uint8_t>(letter)) {
                throw std::runtime_error("not a Vorbis setup packet");
            }
        }
    }

    const std::uint32_t books = in.get(8) + 1;
    std::uint32_t books_var = 0;
    for (std::uint32_t i = 0; i < books; ++i) {
        books_var += standard ? vorbis_codebook_variable_bytes(in) : packed_codebook_variable_bytes(in.get(10));
    }
    if (standard) {
        const std::uint32_t transforms = in.get(6) + 1;
        skip_bits(in, static_cast<std::size_t>(transforms) * 16u);
    }

    const std::uint32_t floors = in.get(6) + 1;
    std::uint32_t floors_var = 0;
    for (std::uint32_t i = 0; i < floors; ++i) {
        floors_var += floor_variable_bytes(in, standard);
    }

    const std::uint32_t residues = in.get(6) + 1;
    std::uint32_t residues_var = 0;
    for (std::uint32_t i = 0; i < residues; ++i) {
        residues_var += residue_variable_bytes(in, standard);
    }

    const std::uint32_t maps = in.get(6) + 1;
    std::uint32_t maps_var = 0;
    for (std::uint32_t i = 0; i < maps; ++i) {
        maps_var += mapping_variable_bytes(in, channels, standard);
    }

    const std::uint32_t modes = in.get(6) + 1;
    skip_bits(in, static_cast<std::size_t>(modes) * (standard ? 41u : 9u));
    if (standard && !in.flag()) {
        throw std::runtime_error("Vorbis setup packet without its framing bit");
    }

    const std::uint32_t variable =
        books_var + floors_var + residues_var + maps_var + align4(floors) + align4(modes * 2u);
    return {
        52u + books * 64u + floors * 36u + residues * 28u + maps * 20u + variable,
        92u + books * 72u + floors * 60u + residues * 44u + maps * 32u + variable,
    };
}

}  // namespace

WemDecoderMemory wem_decoder_memory(std::span<const std::uint8_t> vorbis_setup, int channels) {
    return compute_memory(vorbis_setup, channels, true);
}

WemDecoderMemory wem_decoder_memory_from_wem_setup(std::span<const std::uint8_t> wem_setup, int channels) {
    return compute_memory(wem_setup, channels, false);
}

}  // namespace wq::audio
