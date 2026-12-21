#include "audio/wem_setup.h"

#include "audio/bits.h"
#include "audio/wem_codebooks.h"

#include <algorithm>
#include <cstdlib>
#include <stdexcept>
#include <string>

namespace wq::audio {
namespace {

constexpr std::uint32_t kCodebookSync = 0x564342;  // "BCV"
constexpr std::uint32_t kSetupPacket = 5;

// What a codebook decodes to, compared between its two packings.
struct Codebook {
    std::uint32_t dimensions = 0;
    std::uint32_t entries = 0;
    std::vector<std::uint8_t> lengths;  // 0: unused entry
    std::uint32_t lookup_type = 0;
    std::uint32_t minimum = 0;
    std::uint32_t delta = 0;
    std::uint32_t value_bits = 0;
    bool sequence = false;
    std::vector<std::uint32_t> values;

    bool operator==(const Codebook&) const = default;
};

// The largest r with r^dimensions <= entries.
std::uint32_t lookup1_values(std::uint32_t entries, std::uint32_t dimensions) {
    if (dimensions == 0) {
        throw std::runtime_error("Vorbis codebook without dimensions");
    }
    const auto fits = [&](std::uint64_t r) {
        std::uint64_t power = 1;
        for (std::uint32_t i = 0; i < dimensions; ++i) {
            power *= r;
            if (power > entries) {
                return false;
            }
        }
        return true;
    };
    std::uint32_t r = 1;
    while (fits(r + 1)) {
        ++r;
    }
    return r;
}

// Lengths growing by one, each given with how many entries have it.
void read_ordered_lengths(BitReader& in, Codebook& book) {
    auto length = static_cast<std::uint8_t>(in.get(5) + 1);
    while (book.lengths.size() < book.entries) {
        const auto left = static_cast<std::uint32_t>(book.entries - book.lengths.size());
        const auto count = in.get(bit_length(left));
        if (count > left) {
            throw std::runtime_error("Vorbis codebook with too many lengths");
        }
        book.lengths.insert(book.lengths.end(), count, length++);
    }
}

// A length - 1 per entry in `length_bits`; with `sparse`, only for the used.
void read_listed_lengths(BitReader& in, Codebook& book, bool sparse, int length_bits) {
    for (std::uint32_t i = 0; i < book.entries; ++i) {
        const bool used = !sparse || in.flag();
        book.lengths.push_back(used ? static_cast<std::uint8_t>(in.get(length_bits) + 1) : 0);
    }
}

void read_lookup(BitReader& in, Codebook& book, int type_bits) {
    book.lookup_type = in.get(type_bits);
    if (book.lookup_type == 0) {
        return;
    }
    if (book.lookup_type > 2) {
        throw std::runtime_error("Vorbis codebook with an unknown lookup type");
    }
    book.minimum = in.get(32);
    book.delta = in.get(32);
    book.value_bits = in.get(4) + 1;
    book.sequence = in.flag();
    const auto count = book.lookup_type == 1 ? lookup1_values(book.entries, book.dimensions)
                                             : book.entries * book.dimensions;
    book.values.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        book.values.push_back(in.get(static_cast<int>(book.value_bits)));
    }
}

Codebook read_vorbis_codebook(BitReader& in) {
    if (in.get(24) != kCodebookSync) {
        throw std::runtime_error("Vorbis codebook without its sync pattern");
    }
    Codebook book;
    book.dimensions = in.get(16);
    book.entries = in.get(24);
    if (in.flag()) {
        read_ordered_lengths(in, book);
    } else {
        read_listed_lengths(in, book, in.flag(), 5);
    }
    read_lookup(in, book, 4);
    return book;
}

// The packed form: smaller sizes, the size of listed lengths given before
// the sparse flag, lookup type 0 or 1.
Codebook read_packed_codebook(BitReader& in) {
    Codebook book;
    book.dimensions = in.get(4);
    book.entries = in.get(14);
    if (in.flag()) {
        read_ordered_lengths(in, book);
    } else {
        const auto length_bits = static_cast<int>(in.get(3));
        read_listed_lengths(in, book, in.flag(), length_bits);
    }
    read_lookup(in, book, 1);
    return book;
}

struct LibraryBook {
    Codebook book;
    std::uint32_t id = 0;
};

const std::vector<LibraryBook>& codebook_library() {
    static const std::vector<LibraryBook> library = [] {
        std::vector<LibraryBook> books;
        const unsigned count = wavequench_wem_codebook_count();
        books.reserve(count);
        for (unsigned id = 0; id < count; ++id) {
            unsigned size = 0;
            const unsigned char* data = wavequench_wem_codebook(id, &size);
            if (!data) {
                continue;
            }
            BitReader in({data, size});
            books.push_back({read_packed_codebook(in), id});
        }
        return books;
    }();
    return library;
}

// The library has some books twice. The books of one setup are numbered one
// after another, so of equal books the one next to the previous is taken.
std::uint32_t library_id(const std::vector<LibraryBook>& library, const Codebook& book, std::int64_t previous) {
    std::int64_t best = -1;
    for (const auto& entry : library) {
        if (entry.book == book &&
            (best < 0 || std::llabs(entry.id - (previous + 1)) < std::llabs(best - (previous + 1)))) {
            best = entry.id;
        }
    }
    if (best < 0) {
        throw std::runtime_error("a codebook of the encoder isn't in the .wem library");
    }
    return static_cast<std::uint32_t>(best);
}

void copy(BitReader& in, BitWriter& out, int bits) {
    out.put(bits, in.get(bits));
}

void convert_codebooks(BitReader& in, BitWriter& out, std::span<const std::uint16_t> codebook_suffix) {
    const auto& library = codebook_library();
    const auto count = in.get(8) + 1;
    if (codebook_suffix.size() > count) {
        throw std::runtime_error("Vorbis setup has fewer codebooks than expected");
    }
    const auto suffix_start = count - codebook_suffix.size();
    out.put(8, count - 1);
    std::int64_t previous = -1;
    for (std::uint32_t i = 0; i < count; ++i) {
        const auto book = read_vorbis_codebook(in);
        if (i < suffix_start) {
            const auto id = library_id(library, book, previous);
            out.put(10, id);
            previous = id;
            continue;
        }
        const auto id = codebook_suffix[i - suffix_start];
        const auto entry = std::ranges::find(library, id, &LibraryBook::id);
        if (entry == library.end() || entry->book != book) {
            throw std::runtime_error("Vorbis codebook differs from the expected .wem codebook");
        }
        out.put(10, id);
    }
    const auto transforms = in.get(6) + 1;
    for (std::uint32_t i = 0; i < transforms; ++i) {
        in.get(16);  // always 0, left out
    }
}

void convert_floor(BitReader& in, BitWriter& out) {
    if (in.get(16) != 1) {
        throw std::runtime_error(".wem Vorbis has only floor type 1");
    }
    const auto partitions = in.get(5);
    out.put(5, partitions);
    std::vector<std::uint32_t> classes;
    for (std::uint32_t i = 0; i < partitions; ++i) {
        classes.push_back(in.get(4));
        out.put(4, classes.back());
    }
    const auto class_count = classes.empty() ? 0 : *std::ranges::max_element(classes) + 1;
    std::vector<std::uint32_t> dimensions;
    for (std::uint32_t i = 0; i < class_count; ++i) {
        dimensions.push_back(in.get(3) + 1);
        out.put(3, dimensions.back() - 1);
        const auto subclasses = in.get(2);
        out.put(2, subclasses);
        if (subclasses != 0) {
            copy(in, out, 8);  // masterbook
        }
        for (std::uint32_t k = 0; k < (1u << subclasses); ++k) {
            copy(in, out, 8);  // subclass book + 1
        }
    }
    copy(in, out, 2);  // multiplier - 1
    const auto range_bits = static_cast<int>(in.get(4));
    out.put(4, static_cast<std::uint32_t>(range_bits));
    for (const auto partition_class : classes) {
        for (std::uint32_t k = 0; k < dimensions[partition_class]; ++k) {
            copy(in, out, range_bits);
        }
    }
}

void convert_residue(BitReader& in, BitWriter& out) {
    const auto type = in.get(16);
    if (type > 2) {
        throw std::runtime_error("Vorbis residue of an unknown type");
    }
    out.put(2, type);
    for (int i = 0; i < 3; ++i) {
        copy(in, out, 24);  // begin, end, partition size - 1
    }
    const auto classifications = in.get(6) + 1;
    out.put(6, classifications - 1);
    copy(in, out, 8);  // classbook
    std::vector<std::uint32_t> cascades;
    for (std::uint32_t i = 0; i < classifications; ++i) {
        const auto low = in.get(3);
        out.put(3, low);
        const bool more = in.flag();
        out.put(1, more ? 1 : 0);
        const auto high = more ? in.get(5) : 0;
        if (more) {
            out.put(5, high);
        }
        cascades.push_back(high * 8 + low);
    }
    for (const auto cascade : cascades) {
        for (int k = 0; k < 8; ++k) {
            if (cascade & (1u << k)) {
                copy(in, out, 8);
            }
        }
    }
}

void convert_mapping(BitReader& in, BitWriter& out, int channels) {
    if (in.get(16) != 0) {
        throw std::runtime_error("Vorbis mapping of an unknown type");
    }
    const bool has_submaps = in.flag();
    out.put(1, has_submaps ? 1 : 0);
    const auto submaps = has_submaps ? in.get(4) + 1 : 1;
    if (has_submaps) {
        out.put(4, submaps - 1);
    }
    const bool coupled = in.flag();
    out.put(1, coupled ? 1 : 0);
    if (coupled) {
        const auto steps = in.get(8) + 1;
        out.put(8, steps - 1);
        const int channel_bits = bit_length(static_cast<std::uint32_t>(channels - 1));
        for (std::uint32_t i = 0; i < steps; ++i) {
            copy(in, out, channel_bits);  // magnitude
            copy(in, out, channel_bits);  // angle
        }
    }
    copy(in, out, 2);  // reserved
    if (submaps > 1) {
        for (int i = 0; i < channels; ++i) {
            copy(in, out, 4);
        }
    }
    for (std::uint32_t i = 0; i < submaps; ++i) {
        copy(in, out, 8);  // time, unused
        copy(in, out, 8);  // floor
        copy(in, out, 8);  // residue
    }
}

void convert_modes(BitReader& in, BitWriter& out, WemSetup& setup) {
    const auto modes = in.get(6) + 1;
    out.put(6, modes - 1);
    for (std::uint32_t i = 0; i < modes; ++i) {
        const bool long_block = in.flag();
        out.put(1, long_block ? 1 : 0);
        in.get(16);  // window type
        in.get(16);  // transform type
        copy(in, out, 8);
        setup.long_modes.push_back(long_block);
    }
    setup.mode_bits = bit_length(modes - 1);
}

template <typename Convert>
void convert_list(BitReader& in, BitWriter& out, Convert convert) {
    const auto count = in.get(6) + 1;
    out.put(6, count - 1);
    for (std::uint32_t i = 0; i < count; ++i) {
        convert();
    }
}

}  // namespace

WemSetup to_wem_setup(std::span<const std::uint8_t> vorbis_setup, int channels,
                      std::span<const std::uint16_t> codebook_suffix) {
    BitReader in(vorbis_setup);
    if (in.get(8) != kSetupPacket) {
        throw std::runtime_error("not a Vorbis setup packet");
    }
    for (const char letter : std::string("vorbis")) {
        if (in.get(8) != static_cast<std::uint8_t>(letter)) {
            throw std::runtime_error("not a Vorbis setup packet");
        }
    }
    WemSetup setup;
    BitWriter out;
    convert_codebooks(in, out, codebook_suffix);
    convert_list(in, out, [&] { convert_floor(in, out); });
    convert_list(in, out, [&] { convert_residue(in, out); });
    convert_list(in, out, [&] { convert_mapping(in, out, channels); });
    convert_modes(in, out, setup);
    if (!in.flag()) {
        throw std::runtime_error("Vorbis setup packet without its framing bit");
    }
    setup.bytes = out.take();
    return setup;
}

WemSetup to_wem_setup_like(std::span<const std::uint8_t> vorbis_setup, int channels,
                           std::span<const std::uint8_t> original_setup) {
    BitReader in(original_setup);
    const auto count = in.get(8) + 1;
    std::vector<std::uint16_t> ids;
    ids.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        ids.push_back(static_cast<std::uint16_t>(in.get(10)));
    }
    return to_wem_setup(vorbis_setup, channels, ids);
}

}  // namespace wq::audio
