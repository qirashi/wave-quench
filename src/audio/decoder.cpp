#include "audio/decoder.hpp"

extern "C" {
#include <libvgmstream.h>
}

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <utility>

namespace wwtools::audio {
namespace {

// ---------------------------------------------------------------- memory file

// A libstreamfile_t over bytes in memory. vgmstream reopens a file by its name
// for each channel, so the copies share the bytes; other names are refused.
struct MemoryFile {
    libstreamfile_t api{};
    std::shared_ptr<const std::vector<std::uint8_t>> data;
    std::string name;
};

MemoryFile& memory_file(void* user_data) {
    return *static_cast<MemoryFile*>(user_data);
}

libstreamfile_t* open_memory_file(std::shared_ptr<const std::vector<std::uint8_t>> data, std::string name);

int read_memory(void* user_data, std::uint8_t* dst, std::int64_t offset, int length) {
    const auto& bytes = *memory_file(user_data).data;
    if (offset < 0 || length <= 0 || static_cast<std::uint64_t>(offset) >= bytes.size()) {
        return 0;
    }
    const auto available = bytes.size() - static_cast<std::size_t>(offset);
    const auto count = std::min(static_cast<std::size_t>(length), available);
    std::memcpy(dst, bytes.data() + offset, count);
    return static_cast<int>(count);
}

std::int64_t memory_size(void* user_data) {
    return static_cast<std::int64_t>(memory_file(user_data).data->size());
}

const char* memory_name(void* user_data) {
    return memory_file(user_data).name.c_str();
}

libstreamfile_t* reopen_memory(void* user_data, const char* filename) {
    const auto& file = memory_file(user_data);
    return filename && file.name == filename ? open_memory_file(file.data, file.name) : nullptr;
}

void close_memory(libstreamfile_t* libsf) {
    // Owned by vgmstream until here.
    const std::unique_ptr<MemoryFile> file(static_cast<MemoryFile*>(libsf->user_data));
}

libstreamfile_t* open_memory_file(std::shared_ptr<const std::vector<std::uint8_t>> data, std::string name) {
    auto file = std::make_unique<MemoryFile>();
    file->data = std::move(data);
    file->name = std::move(name);
    file->api.user_data = file.get();
    file->api.read = read_memory;
    file->api.get_size = memory_size;
    file->api.get_name = memory_name;
    file->api.open = reopen_memory;
    file->api.close = close_memory;
    return &file.release()->api;
}

struct StreamFileCloser {
    void operator()(libstreamfile_t* libsf) const noexcept { libstreamfile_close(libsf); }
};

// ---------------------------------------------------------------- log

// vgmstream's log is global; what it says while a file opens on this thread
// goes into the error.
thread_local std::string last_log;

void keep_log(int /*level*/, const char* text) {
    if (text) {
        last_log = text;
        while (!last_log.empty() && (last_log.back() == '\n' || last_log.back() == '\r')) {
            last_log.pop_back();
        }
    }
}

std::runtime_error open_error(const std::string& name) {
    std::string message = "vgmstream doesn't recognise " + name;
    if (!last_log.empty()) {
        message += ": " + last_log;
    }
    return std::runtime_error(message);
}

}  // namespace

struct Decoder::Library {
    libvgmstream_t* handle = nullptr;

    Library() : handle(libvgmstream_init()) {
        if (!handle) {
            throw std::runtime_error("vgmstream: out of memory");
        }
    }
    ~Library() { libvgmstream_free(handle); }
    Library(const Library&) = delete;
    Library& operator=(const Library&) = delete;
};

double StreamFormat::seconds() const noexcept {
    return sample_rate > 0 ? static_cast<double>(samples) / sample_rate : 0.0;
}

Decoder::Decoder(std::vector<std::uint8_t> data, std::string name) : library_(std::make_unique<Library>()) {
    libvgmstream_set_log(LIBVGMSTREAM_LOG_LEVEL_INFO, keep_log);
    last_log.clear();

    libvgmstream_config_t config{};
    config.ignore_loop = true;
    config.force_sfmt = LIBVGMSTREAM_SFMT_FLOAT;
    libvgmstream_setup(library_->handle, &config);

    // vgmstream reopens the file as needed and doesn't keep this handle.
    const std::unique_ptr<libstreamfile_t, StreamFileCloser> file(
        open_memory_file(std::make_shared<const std::vector<std::uint8_t>>(std::move(data)), name));
    if (libvgmstream_open_stream(library_->handle, file.get(), 0) < 0) {
        throw open_error(name);
    }

    const auto& info = *library_->handle->format;
    if (info.channels <= 0 || info.sample_rate <= 0 || info.sample_format != LIBVGMSTREAM_SFMT_FLOAT) {
        throw std::runtime_error("vgmstream: unexpected output format of " + name);
    }
    format_.channels = info.channels;
    format_.sample_rate = info.sample_rate;
    format_.samples = info.play_samples;
    format_.codec = info.codec_name;
}

Decoder::~Decoder() = default;

std::size_t Decoder::read(std::span<float> out) {
    const auto channels = static_cast<std::size_t>(format_.channels);
    const auto frames = static_cast<int>(std::min<std::size_t>(out.size() / channels, INT_MAX));
    if (done_ || frames == 0) {
        return 0;
    }
    if (libvgmstream_fill(library_->handle, out.data(), frames) < 0) {
        throw std::runtime_error("vgmstream: decoding failed");
    }
    const auto& decoder = *library_->handle->decoder;
    const auto written = static_cast<std::size_t>(std::max(decoder.buf_samples, 0));
    done_ = decoder.done;
    position_ += static_cast<std::int64_t>(written);
    return written;
}

void Decoder::seek(std::int64_t frame) {
    const auto target = std::clamp<std::int64_t>(frame, 0, format_.samples);
    // A seek doesn't clear vgmstream's end of decoding: after the end it
    // would give nothing more. The reset clears it.
    libvgmstream_reset(library_->handle);
    libvgmstream_seek(library_->handle, target);
    const auto position = libvgmstream_get_play_position(library_->handle);
    position_ = position >= 0 ? position : target;
    done_ = position_ >= format_.samples;
}

// ---------------------------------------------------------------- WAV

namespace {

void put_u16(std::vector<std::uint8_t>& out, std::uint16_t value) {
    out.push_back(static_cast<std::uint8_t>(value));
    out.push_back(static_cast<std::uint8_t>(value >> 8));
}

void put_u32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    put_u16(out, static_cast<std::uint16_t>(value));
    put_u16(out, static_cast<std::uint16_t>(value >> 16));
}

void put_tag(std::vector<std::uint8_t>& out, const char (&tag)[5]) {
    out.insert(out.end(), tag, tag + 4);
}

std::int16_t to_pcm16(float sample) {
    return static_cast<std::int16_t>(std::lround(std::clamp(sample, -1.0f, 1.0f) * 32767.0f));
}

}  // namespace

Pcm decode_all(Decoder& decoder) {
    const auto& format = decoder.format();
    const auto channels = static_cast<std::size_t>(format.channels);
    Pcm pcm{format.channels, format.sample_rate, {}};
    pcm.samples.reserve(static_cast<std::size_t>(std::max<std::int64_t>(format.samples, 0)) * channels);
    std::vector<float> buffer(4096 * channels);
    decoder.seek(0);
    while (const auto frames = decoder.read(buffer)) {
        pcm.samples.insert(pcm.samples.end(), buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(frames * channels));
    }
    return pcm;
}

std::vector<std::uint8_t> decode_to_wav(Decoder& decoder) {
    const auto& format = decoder.format();
    const auto channels = static_cast<std::uint16_t>(format.channels);
    const auto rate = static_cast<std::uint32_t>(format.sample_rate);
    constexpr std::uint16_t kBytesPerSample = 2;

    const Pcm decoded = decode_all(decoder);
    std::vector<std::uint8_t> pcm;
    pcm.reserve(decoded.samples.size() * kBytesPerSample);
    for (const float sample : decoded.samples) {
        put_u16(pcm, static_cast<std::uint16_t>(to_pcm16(sample)));
    }
    if (pcm.size() > UINT32_MAX - 36) {
        throw std::runtime_error("the sound is too long for a WAV file");
    }

    std::vector<std::uint8_t> wav;
    wav.reserve(44 + pcm.size());
    put_tag(wav, "RIFF");
    put_u32(wav, static_cast<std::uint32_t>(36 + pcm.size()));
    put_tag(wav, "WAVE");
    put_tag(wav, "fmt ");
    put_u32(wav, 16);
    put_u16(wav, 1);  // PCM
    put_u16(wav, channels);
    put_u32(wav, rate);
    put_u32(wav, rate * channels * kBytesPerSample);
    put_u16(wav, static_cast<std::uint16_t>(channels * kBytesPerSample));
    put_u16(wav, kBytesPerSample * 8);
    put_tag(wav, "data");
    put_u32(wav, static_cast<std::uint32_t>(pcm.size()));
    wav.insert(wav.end(), pcm.begin(), pcm.end());
    return wav;
}

}  // namespace wwtools::audio
