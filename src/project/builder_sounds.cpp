#include "core/media_names.h"
#include "core/paths.h"
#include "core/strings.h"
#include "project/project_builder.h"

#include <wwiser/hierarchy.h>
#include <wwiser/names.h>
#include <wwiser/parser.h>
#include <wwiser/wem.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <format>
#include <iterator>
#include <stdexcept>
#include <utility>

// The Actor-Mixer Hierarchy: sounds, containers and actor-mixers, one work
// Sounds and their sources: .wem in each language and source plugins.

namespace wq::project {
namespace {

std::filesystem::path original_wav(std::string_view short_name) {
    std::string path(short_name);
    std::ranges::replace(path, '\\', '/');
    const auto relative = wwiser::utf8_to_path(path);
    if (relative.empty() || relative.has_root_path()) {
        return {};
    }
    for (auto part = relative.begin(); part != relative.end(); ++part) {
        const auto text = wwiser::path_to_utf8(*part);
        if (!valid_file_component(text)) {
            return {};
        }
        // Every exported source is a WAV file. A folder with that suffix
        // could collide with another source's filename.
        if (std::next(part) != relative.end() && lowercase(text).ends_with(".wav")) {
            return {};
        }
    }
    return relative.lexically_normal();
}

std::string audio_path_key(std::filesystem::path path) {
    return lowercase(wwiser::path_to_utf8(path.make_preferred()));
}

std::string shared_wav_name(const MediaReader& media, MediaReader::StreamCache& cache,
                            const std::optional<MediaLocation>& copy) {
    if (!copy) {
        return "missing.wav";
    }
    try {
        const auto wem = media.read(*copy, cache);
        const auto* data = wem.empty() ? "" : reinterpret_cast<const char*>(wem.data());
        const std::string_view bytes(data, wem.size());
        const auto fingerprint = Guid::from_key(bytes).text();
        return fingerprint.substr(1, fingerprint.size() - 2) + ".wav";
    } catch (const std::runtime_error&) {
        return "unreadable.wav";
    }
}

}  // namespace

void ProjectBuilder::apply_sound(const wwiser::Object& obj, const NodeView& initial, ProjectObject& out) {
    const std::vector<wwiser::MediaRef> sources = wwiser::Hierarchy::sources(obj);
    if (sources.empty()) {
        add_plugin_source(initial, out);
        add_active_sources(out);
        return;
    }
    const wwiser::MediaRef& source = sources.front();
    apply_media_settings(source, out);

    const std::int64_t sound_id = id_of(obj);
    // A voice has a source per language, each one active in its language.
    const std::string& bank = obj.root().bank_name();
    if (source.language_specific) {
        set_flag(out, "IsVoice", true);
        if (const auto voices = voices_.find(sound_id); voices != voices_.end()) {
            for (const VoiceSource& voice : voices->second) {
                add_source(out, {sound_id, voice.media_id, voice.language, bank, voice.volume_offset});
            }
            if (voices->second.size() < model_.languages.size()) {
                note(Text::ExportVoicesMissingLanguages);
            }
        }
    } else {
        add_source(out, {sound_id, source.source_id, "SFX", bank});
    }
    add_active_sources(out);
}

void ProjectBuilder::apply_media_settings(const wwiser::MediaRef& source, ProjectObject& out) {
    const std::int64_t codec = source.plugin_id >> 16;
    if (codec != 4) {  // Vorbis is the default conversion
        if (const auto ref = conversion_ref(codec)) {
            set_flag(out, "OverrideConversion", true);
            out.reference("Conversion", *ref);
        }
    }
    if (source.storage != wwiser::MediaStorage::Bank) {
        set_flag(out, "IsStreamingEnabled", true, true);
    }
    const NodeView bits(NodeView(source.source).object("AkMediaInformation").field("uSourceBits"));
    if (bits.integer_or("bNonCachable", 0) != 0) {
        set_flag(out, "IsNonCachable", true, true);
    }
    if (source.storage == wwiser::MediaStorage::Prefetch) {
        set_flag(out, "IsZeroLantency", true, true);
        if (const auto ms = prefetch_ms(NodeView(source.source), source.source_id); ms && *ms != 100) {
            set_int(out, "PreFetchLength", PropType::Int16, *ms, true);
        }
    }
}

void ProjectBuilder::add_active_sources(ProjectObject& sound) {
    if (sound.children().empty()) {
        return;
    }
    XmlElement& active = sound.section("ActiveSourceList");
    for (const ProjectObject& child : sound.children()) {
        XmlElement& ref = active.add(object_ref({child.name(), child.id(), std::nullopt}, "ActiveSource"));
        ref.attr("Platform", "Linked");
    }
}

// A sound playing a plugin (silence, tone...) instead of a .wem: the bank
// source names the CAkFxCustom with the plugin parameters; its id is kept as
// the ShortID of the SourcePlugin.
void ProjectBuilder::add_plugin_source(const NodeView& initial, ProjectObject& sound) {
    const NodeView data = initial.object("AkBankSourceData");
    const std::int64_t plugin_id = data.integer_or("ulPluginID", 0);
    const PluginLayout* plugin = plugin_layout(plugin_id);
    if (plugin == nullptr || plugin->id.type != kPluginSource) {
        note(Text::ExportPluginSourceNotCarried, plugin_label(plugin_id));
        return;
    }
    const std::int64_t fx_id = data.object("AkMediaInformation").integer_or("sourceID", 0);
    ProjectObject source("SourcePlugin", std::string(plugin->name),
                       Guid::from_key(std::format("plugin-source:{}", fx_id)), static_cast<std::uint32_t>(fx_id));
    source.attr("PluginName", std::string(plugin->name));
    source.attr("CompanyID", std::to_string(plugin->id.company));
    source.attr("PluginID", std::to_string(plugin->id.number));
    const auto effect = effects_.find(fx_id);
    if (plugin->source == LayoutSource::Unknown) {
        note(Text::ExportSourceLayoutUnknown, plugin->name);
    } else if (effect == effects_.end()) {
        note(Text::ExportSourceParamsNotFound, plugin->name);
    } else if (const auto values = decode_params(*plugin, effect->second.params, effect->second.big_endian)) {
        apply_plugin_values(effect->second, *plugin, *values, source);
    } else {
        note(Text::ExportSourceParamsSize, plugin->name);
    }
    source.inner("Language").text("SFX");
    sound.add_child(std::move(source));
}

void ProjectBuilder::add_source(ProjectObject& sound, const SourceSpec& spec) {
    const std::int64_t media_id = spec.media_id;
    const std::string& language = spec.language;
    const auto language_folder = language == "SFX" ? std::filesystem::path("SFX")
                                                   : std::filesystem::path("Voices") / wwiser::utf8_to_path(language);
    const auto [job, inserted] = audio_jobs_.try_emplace(std::pair(media_id, language), model_.audio.size());
    if (inserted) {
        std::optional<MediaLocation> best;
        std::optional<MediaLocation> shared_fallback;
        const auto target_lang = lowercase(language);
        const auto prefer = [](std::optional<MediaLocation>& slot, const MediaLocation& loc) {
            if (!slot || (slot->prefetch && !loc.prefetch)) {
                slot = loc;
            }
        };
        for (const MediaLocation& location : workspace_.locate_media(media_id)) {
            const auto loc_lang = lowercase(media_language(location));
            if (target_lang == "sfx" || loc_lang == target_lang) {
                prefer(best, location);
            } else if (loc_lang == "sfx") {
                prefer(shared_fallback, location);
            }
        }
        if (!best) {
            best = shared_fallback;
        }
        std::filesystem::path relative;
        if (options_.originals.empty()) {
            // Standalone exports keep the folder of the first bank using this media ID.
            const auto& folder = media_folder_.try_emplace(media_id, spec.bank_folder).first->second;
            relative = wwiser::utf8_to_path(folder) / std::format("{}.wav", media_id);
            if (options_.use_source_paths) {
                if (const auto* names = workspace_.names()) {
                    if (auto wav = original_wav(raw_media_source_wav(names, media_id, language));
                        !wav.empty() && !audio_paths_.contains(audio_path_key(language_folder / wav))) {
                        relative = std::move(wav);
                    }
                }
                for (std::size_t suffix = 2; !audio_paths_.insert(audio_path_key(language_folder / relative)).second;
                     ++suffix) {
                    relative = wwiser::utf8_to_path(folder) / std::format("{}_{}.wav", media_id, suffix);
                }
            }
        } else {
            relative = std::filesystem::path("Wave Quench") / std::to_string(media_id) /
                       shared_wav_name(media_, media_cache_, best);
        }
        model_.audio.push_back({media_id, language_folder / relative, best, {}});
    }

    // A music track has several sources: the key also names the .wem.
    const std::string key = spec.music ? std::format("source:{}:{}:{}:{}", spec.sound_id, language, media_id, spec.copy)
                                       : std::format("source:{}:{}", spec.sound_id, language);
    auto stem = source_file_name(workspace_.names(), media_id, language);
    if (stem.empty()) {
        stem = std::to_string(media_id);
    }
    const auto base = clean_name(stem);
    auto name = spec.copy == 0 ? base : std::format("{}_{}", base, spec.copy + 1);
    for (std::size_t suffix = spec.copy + 2; std::ranges::any_of(
             sound.children(), [&](const ProjectObject& child) { return lowercase(child.name()) == lowercase(name); });
         ++suffix) {
        name = std::format("{}_{}", base, suffix);
    }
    ProjectObject source("AudioFileSource", name, Guid::from_key(key));
    if (spec.volume_offset != 0) {
        source.set("VolumeOffset", PropType::Real64, spec.volume_offset, true);
    }
    source.inner("Language").text(language);
    auto relative = model_.audio[job->second].relative.lexically_relative(language_folder);
    source.inner("AudioFile").text(wwiser::path_to_utf8(relative.make_preferred()));
    source.inner("MediaIDList").add("MediaID").attr("ID", std::to_string(media_id));
    sound.add_child(std::move(source));
}

std::vector<std::string> ProjectBuilder::voice_languages(std::int64_t media_id, const std::string& fallback) const {
    std::vector<std::string> languages;
    for (const MediaLocation& location : workspace_.locate_media(media_id)) {
        std::string language = media_language(location);
        if (language != "SFX" && std::ranges::find(languages, language) == languages.end()) {
            languages.push_back(std::move(language));
        }
    }
    if (languages.empty()) {
        languages.push_back(fallback);
    }
    return languages;
}

std::optional<std::int64_t> ProjectBuilder::prefetch_ms(const NodeView& source, std::int64_t media_id) const {
    const auto in_memory = source.object("AkMediaInformation").integer("uInMemoryMediaSize");
    const auto copy = workspace_.preferred_copy(media_id);
    if (!in_memory || !copy || copy->prefetch) {
        return std::nullopt;
    }
    const std::vector<std::uint8_t> bytes = media_.read(*copy, media_cache_);
    const auto info = wwiser::read_wem_info(bytes);
    if (!info || info->bytes_per_second == 0 || *in_memory <= static_cast<std::int64_t>(info->data_offset)) {
        return std::nullopt;
    }
    const double audio_bytes = static_cast<double>(*in_memory - static_cast<std::int64_t>(info->data_offset));
    return static_cast<std::int64_t>(std::ceil(audio_bytes * 1000.0 / info->bytes_per_second));
}

std::optional<double> ProjectBuilder::media_duration_ms(std::int64_t media_id) const {
    const auto copy = workspace_.preferred_copy(media_id);
    if (!copy || copy->prefetch) {
        return std::nullopt;
    }
    const auto info = wwiser::read_wem_info(media_.read(*copy, media_cache_));
    if (!info || !info->exact_length()) {
        return std::nullopt;
    }
    const auto seconds = info->seconds();
    return seconds ? std::optional(*seconds * 1000.0) : std::nullopt;
}


}  // namespace wq::project
