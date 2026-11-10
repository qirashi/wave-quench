#include "project/project_files.h"

#include "core/files.h"
#include "i18n/texts.h"
#include "project/curves.h"

#include <algorithm>
#include <array>
#include <format>
#include <span>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace wq::project {
namespace {

constexpr std::string_view kSchemaVersion = "97";

void write_text(const std::filesystem::path& file, const std::string& text, i18n::Language language) {
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(text.data());
    write_project_file(file, std::span(bytes, text.size()), language);
}

// A string property with a value for the Windows platform.
XmlElement platform_string(std::string_view name, std::string_view value) {
    XmlElement property("Property");
    property.attr("Name", std::string(name)).attr("Type", "string");
    property.add("ValueList").add("Value").attr("Platform", "Windows").text(std::string(value));
    return property;
}

XmlElement string_property(std::string_view name, std::string_view value) {
    XmlElement property("Property");
    property.attr("Name", std::string(name)).attr("Type", "string").attr("Value", std::string(value));
    return property;
}

// A curve Init.bnk doesn't have: volume to -200 dB and LPF to 100, HPF off.
ObsOccCurve default_obs_occ(ObsOccInput input, ObsOccOutput output) {
    const bool volume = output == ObsOccOutput::Volume;
    ObsOccCurve curve{input, output, output != ObsOccOutput::Highpass, {}};
    curve.curve.scaling = volume ? CurveScaling::DB : CurveScaling::None;
    curve.curve.points = {{0, 0, CurveShape::Linear}, {100, volume ? -200.0 : 100.0, CurveShape::Linear}};
    return curve;
}

ObsOccCurve obs_occ_curve(std::span<const ObsOccCurve> curves, ObsOccInput input, ObsOccOutput output) {
    const auto found = std::ranges::find_if(
        curves, [&](const ObsOccCurve& curve) { return curve.input == input && curve.output == output; });
    return found != curves.end() ? *found : default_obs_occ(input, output);
}

// The obstruction/occlusion curves every project has (the authoring tool refuses a
// project without them), as Init.bnk has them.
XmlElement environmental_settings(std::span<const ObsOccCurve> curves) {
    constexpr std::array<std::pair<ObsOccInput, std::string_view>, 2> inputs{{
        {ObsOccInput::Obstruction, "Obstruction"},
        {ObsOccInput::Occlusion, "Occlusion"},
    }};
    constexpr std::array<std::pair<ObsOccOutput, std::string_view>, 3> outputs{{
        {ObsOccOutput::Volume, "Volume"},
        {ObsOccOutput::Lowpass, "LPF"},
        {ObsOccOutput::Highpass, "HPF"},
    }};
    XmlElement settings("EnvironmentalSettings");
    XmlElement& list = settings.add("ObsOccCurves");
    list.add("Comment").text("");
    int index = 0;
    for (const auto& [input, input_name] : inputs) {
        for (const auto& [output, output_name] : outputs) {
            const ObsOccCurve curve = obs_occ_curve(curves, input, output);
            XmlElement& element = list.add("ObsOccCurve");
            element.attr("CurveXType", std::string(input_name)).attr("CurveYType", std::string(output_name));
            XmlElement& platform = element.add("PlatformCurve");
            platform.attr("Platform", "Linked").attr("EnableCurve", curve.enabled ? "true" : "false");
            platform.add(curve_xml(curve.curve, "", curve_flags(curve.curve.scaling, false),
                                   Guid::from_key(std::format("obsocc:{}", index++))));
        }
    }
    return settings;
}

}  // namespace

std::string project_document(const ProjectModel& model) {
    XmlElement document("WwiseDocument");
    document.attr("Type", "Project")
        .attr("SchemaVersion", std::string(kSchemaVersion))
        .attr("WwiseVersion", "v2019.2.9")
        .attr("WwiseBuild", "7459");
    XmlElement& project = document.add("ProjectInfo").add("Project");
    project.attr("Name", model.name).attr("ID", Guid::from_key("project:" + model.name).text());

    project.add("Platforms")
        .add("Platform")
        .attr("Name", "Windows")
        .attr("ReferencePlatform", "Windows")
        .attr("ID", Guid::from_key("platform:windows").text());

    XmlElement& languages = project.add("LanguageList");
    std::vector<std::string> names = model.languages;
    if (names.empty()) {
        names.push_back("English(US)");
    }
    for (const std::string_view fixed : {"External", "Mixed", "SFX"}) {
        names.emplace_back(fixed);
    }
    for (const std::string& name : names) {
        languages.add("Language").attr("Name", name).attr("ID", Guid::from_key("language:" + name).text());
    }

    XmlElement& properties = project.add("PropertyList");
    if (names.front() != "English(US)") {
        properties.add(string_property("DefaultLanguage", names.front()));
    }
    properties.add(platform_string("ExternalSourcesInputPath", ""));
    properties.add(platform_string("ExternalSourcesOutputPath", "GeneratedSoundBanks\\Windows\\"));
    properties.add(string_property("SoundBankHeaderFilePath", "GeneratedSoundBanks\\"));
    properties.add(platform_string("SoundBankPaths", "GeneratedSoundBanks\\Windows\\"));
    properties.add(platform_string("SoundBankPostGenerateCustomCmdDescription", "Copy Streamed Files"));
    properties.add(platform_string(
        "SoundBankPostGenerateCustomCmdLines",
        "\"$(CopyStreamedFilesExePath)\" -info \"$(InfoFilePath)\" -outputpath \"$(SoundBankPath)\" -banks "
        "\"$(SoundBankListAsTextFile)\" -languages \"$(LanguageList)\""));
    properties.add(platform_string("SoundBankPreGenerateCustomCmdDescription", ""));
    properties.add(platform_string("SoundBankPreGenerateCustomCmdLines", ""));
    properties.add(string_property("WwiseVersionWhenCreated",
                                   "Branch=wwise_v2019.2|Build=7459|VersionName=v2019.2.9|Config=Release"));

    project.add(environmental_settings(model.obs_occ_curves));
    project.add("DefaultConversion")
        .attr("Name", "Default Conversion Settings")
        .attr("ID", model.default_conversion.text());

    XmlElement& folders = project.add("PhysicalFolderList");
    for (const Category& category : kAllCategories) {
        XmlElement& folder = folders.add("PhysicalFolder");
        folder.attr("Path", std::string(category.folder));
        folder.add("WorkUnit")
            .attr("Name", std::string(category.folder))
            .attr("ID", Guid::from_key(std::format("folder:{}", category.folder)).text())
            .attr("PersistMode", "Standalone");
    }
    return xml_document(document);
}

std::string work_unit_document(const WorkUnit& unit) {
    XmlElement document("WwiseDocument");
    document.attr("Type", "WorkUnit").attr("ID", unit.id.text()).attr("SchemaVersion", std::string(kSchemaVersion));
    XmlElement& element = document.add(std::string(unit.category.section)).add("WorkUnit");
    element.attr("Name", unit.name).attr("ID", unit.id.text()).attr("PersistMode", "Standalone");
    if (!unit.objects.empty()) {
        XmlElement& children = element.add("ChildrenList");
        for (const ProjectObject& object : unit.objects) {
            children.add(object.to_xml());
        }
    }
    return xml_document(document);
}

void write_project_file(const std::filesystem::path& file, std::span<const std::uint8_t> bytes,
                        i18n::Language language) {
    try {
        wq::write_bytes(file, bytes);
    } catch (const std::exception&) {
        throw std::runtime_error(i18n::format(language, i18n::Text::ExportCouldntWrite, file.string()));
    }
}

void write_project_files(ProjectModel& model, const std::filesystem::path& folder, i18n::Language language) {
    for (const Category& category : kAllCategories) {
        const bool has_default = std::ranges::any_of(model.work_units, [&](const WorkUnit& unit) {
            return unit.category.folder == category.folder && unit.name == kDefaultWorkUnit;
        });
        if (!has_default) {
            const std::string name(kDefaultWorkUnit);
            model.work_units.push_back({category, name, work_unit_id(category, name), {}});
        }
    }
    write_text(folder / (model.name + ".wproj"), project_document(model), language);
    for (const WorkUnit& unit : model.work_units) {
        write_text(folder / std::string(unit.category.folder) / (unit.name + ".wwu"), work_unit_document(unit),
                   language);
    }
}

}  // namespace wq::project
