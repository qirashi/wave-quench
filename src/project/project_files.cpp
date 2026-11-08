#include "project/project_files.hpp"

#include <algorithm>
#include <format>
#include <fstream>
#include <stdexcept>
#include <string_view>

namespace wwtools::project {
namespace {

constexpr std::string_view kSchemaVersion = "97";

void write_text(const std::filesystem::path& file, const std::string& text) {
    std::filesystem::create_directories(file.parent_path());
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    if (!out) {
        throw std::runtime_error(std::format("Не удалось записать {}", file.string()));
    }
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

// The obstruction/occlusion curves every project has (Wwise refuses a
// project without them): volume to -200 dB and LPF to 100, HPF off.
XmlElement environmental_settings() {
    XmlElement settings("EnvironmentalSettings");
    XmlElement& curves = settings.add("ObsOccCurves");
    curves.add("Comment").text("");
    int index = 0;
    for (const std::string_view x : {"Obstruction", "Occlusion"}) {
        for (const std::string_view y : {"Volume", "LPF", "HPF"}) {
            XmlElement& curve = curves.add("ObsOccCurve");
            curve.attr("CurveXType", std::string(x)).attr("CurveYType", std::string(y));
            XmlElement& platform = curve.add("PlatformCurve");
            platform.attr("Platform", "Linked").attr("EnableCurve", y == "HPF" ? "false" : "true");
            XmlElement& data = platform.add("Curve");
            data.attr("Name", "").attr("ID", Guid::from_key(std::format("obsocc:{}", index++)).text());
            const bool volume = y == "Volume";
            data.add("PropertyList")
                .add("Property")
                .attr("Name", "Flags")
                .attr("Type", "int32")
                .attr("Value", volume ? "3" : "1");
            XmlElement& points = data.add("PointList");
            XmlElement& first = points.add("Point");
            first.add("XPos").text("0");
            first.add("YPos").text("0");
            first.add("Flags").text("5");
            XmlElement& last = points.add("Point");
            last.add("XPos").text("100");
            last.add("YPos").text(volume ? "-200" : "100");
            last.add("Flags").text("37");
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

    project.add(environmental_settings());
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
        for (const WwiseObject& object : unit.objects) {
            children.add(object.to_xml());
        }
    }
    return xml_document(document);
}

void write_project_files(ProjectModel& model, const std::filesystem::path& folder) {
    for (const Category& category : kAllCategories) {
        const bool has_default = std::ranges::any_of(model.work_units, [&](const WorkUnit& unit) {
            return unit.category.folder == category.folder && unit.name == kDefaultWorkUnit;
        });
        if (!has_default) {
            const std::string name(kDefaultWorkUnit);
            model.work_units.push_back({category, name, work_unit_id(category, name), {}});
        }
    }
    write_text(folder / (model.name + ".wproj"), project_document(model));
    for (const WorkUnit& unit : model.work_units) {
        write_text(folder / std::string(unit.category.folder) / (unit.name + ".wwu"), work_unit_document(unit));
    }
}

}  // namespace wwtools::project
