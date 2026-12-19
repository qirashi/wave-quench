#include "audio/wem_decoder_memory.h"

#include <array>

namespace wq::audio {
namespace {

struct Entry {
    int channels;
    long small_block;
    long large_block;
    int quality;
    WemDecoderMemory memory;
};

// Wwise 2019.2.9, `WwiseConsole convert-external-source` of mono and stereo
// sounds at 8000–48000 Hz with the Vorbis quality 0..10.
// Mono Q0–Q1 with 256/2048 blocks was also measured in Wwise 2023.1.4.
constexpr std::array kMeasured = {
    Entry{1, 256, 2048, 0, {17892, 18292}},  Entry{1, 256, 2048, 1, {15492, 15892}},
    Entry{1, 256, 2048, 2, {16192, 16616}},  Entry{1, 256, 2048, 3, {16872, 17296}},
    Entry{1, 256, 2048, 4, {18180, 18636}},  Entry{1, 256, 2048, 5, {19956, 20436}},
    Entry{1, 256, 2048, 6, {20128, 20608}},  Entry{1, 256, 2048, 7, {18436, 18916}},
    Entry{1, 256, 2048, 8, {20904, 21400}},  Entry{1, 256, 2048, 9, {21480, 21976}},
    Entry{1, 256, 2048, 10, {21480, 21976}}, Entry{1, 512, 512, 0, {13788, 14032}},
    Entry{1, 512, 512, 1, {13788, 14032}},   Entry{1, 512, 512, 2, {13788, 14032}},
    Entry{1, 512, 512, 3, {13788, 14032}},   Entry{1, 512, 512, 4, {13788, 14032}},
    Entry{1, 512, 512, 5, {13788, 14032}},   Entry{1, 512, 512, 6, {13788, 14032}},
    Entry{1, 512, 512, 7, {13788, 14032}},   Entry{1, 512, 512, 8, {13788, 14032}},
    Entry{1, 512, 512, 9, {13788, 14032}},   Entry{1, 512, 512, 10, {13788, 14032}},
    Entry{1, 512, 1024, 1, {17692, 18116}},  Entry{1, 512, 1024, 2, {17692, 18116}},
    Entry{1, 512, 1024, 3, {17692, 18116}},  Entry{1, 512, 1024, 4, {17692, 18116}},
    Entry{1, 512, 1024, 5, {18892, 19332}},  Entry{1, 512, 1024, 6, {18892, 19332}},
    Entry{1, 512, 1024, 7, {18892, 19332}},  Entry{1, 512, 1024, 8, {18892, 19332}},
    Entry{1, 512, 1024, 9, {18892, 19332}},  Entry{1, 512, 1024, 10, {18892, 19332}},
    Entry{1, 1024, 1024, 0, {16452, 16848}}, Entry{2, 256, 2048, 0, {15116, 15532}},
    Entry{2, 256, 2048, 1, {13300, 13716}},  Entry{2, 256, 2048, 2, {14316, 14764}},
    Entry{2, 256, 2048, 3, {14540, 14988}},  Entry{2, 256, 2048, 4, {16080, 16560}},
    Entry{2, 256, 2048, 5, {16596, 17076}},  Entry{2, 256, 2048, 6, {18240, 18736}},
    Entry{2, 256, 2048, 7, {18240, 18736}},  Entry{2, 256, 2048, 8, {19488, 19984}},
    Entry{2, 256, 2048, 9, {19776, 20272}},  Entry{2, 256, 2048, 10, {19776, 20272}},
    Entry{2, 512, 512, 0, {9200, 9436}},     Entry{2, 512, 512, 1, {9200, 9436}},
    Entry{2, 512, 512, 2, {9200, 9436}},     Entry{2, 512, 512, 3, {9200, 9436}},
    Entry{2, 512, 512, 4, {9200, 9436}},     Entry{2, 512, 512, 5, {9200, 9436}},
    Entry{2, 512, 512, 6, {9200, 9436}},     Entry{2, 512, 512, 7, {9200, 9436}},
    Entry{2, 512, 512, 8, {9200, 9436}},     Entry{2, 512, 512, 9, {9200, 9436}},
    Entry{2, 512, 512, 10, {9200, 9436}},    Entry{2, 512, 1024, 1, {13076, 13492}},
    Entry{2, 512, 1024, 2, {13076, 13492}},  Entry{2, 512, 1024, 3, {13076, 13492}},
    Entry{2, 512, 1024, 4, {13076, 13492}},  Entry{2, 512, 1024, 5, {15920, 16360}},
    Entry{2, 512, 1024, 6, {15920, 16360}},  Entry{2, 512, 1024, 7, {15920, 16360}},
    Entry{2, 512, 1024, 8, {15920, 16360}},  Entry{2, 512, 1024, 9, {15920, 16360}},
    Entry{2, 512, 1024, 10, {15920, 16360}}, Entry{2, 1024, 1024, 0, {13268, 13680}},
};

}  // namespace

std::optional<WemDecoderMemory> wem_decoder_memory(int channels, long small_block, long large_block, int quality) {
    for (const auto& entry : kMeasured) {
        if (entry.channels == channels && entry.small_block == small_block && entry.large_block == large_block &&
            entry.quality == quality) {
            return entry.memory;
        }
    }
    return std::nullopt;
}

}  // namespace wq::audio
