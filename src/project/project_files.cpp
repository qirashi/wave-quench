#include "project/project_files.h"

#include "core/files.h"
#include "i18n/texts.h"
#include "project/curves.h"
#include "project/project_2023.h"

#include <wwiser/parser.h>

#include <algorithm>
#include <array>
#include <format>
#include <span>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace wq::project {
namespace {

constexpr Category kMetadata{"Metadata", "Metadatas"};
constexpr std::string_view kCopyStreamedCmd =
    "\"$(CopyStreamedFilesExePath)\" -info \"$(InfoFilePath)\" -outputpath \"$(SoundBankPath)\" -banks "
    "\"$(SoundBankListAsTextFile)\" -languages \"$(LanguageList)\"";
constexpr std::string_view kEncryptDesc = "Encrypt SoundBank Headers";
constexpr std::string_view kEncryptCmd =
    "powershell.exe -NoProfile -ExecutionPolicy Bypass -File \"$(WwiseProjectPath)\\Tools\\encrypt_banks.ps1\" "
    "-SoundBankPath \"$(SoundBankPath)\\.\"";
constexpr std::string_view kEncryptBanksScript =
    "param(\n"
    "    [Parameter(Mandatory = $true)][string]$SoundBankPath,\n"
    "    [string]$XorpadPath = ''\n"
    ")\n"
    "$ErrorActionPreference = 'Stop'\n"
    "\n"
    "if ([string]::IsNullOrEmpty($XorpadPath)) {\n"
    "    $XorpadPath = Join-Path (Split-Path -Parent $MyInvocation.MyCommand.Path) 'xorpad.bin'\n"
    "}\n"
    "\n"
    "$key = [System.IO.File]::ReadAllBytes($XorpadPath)\n"
    "if ($key.Length -lt 12) {\n"
    "    throw \"xorpad file is too short ($($key.Length) bytes): $XorpadPath\"\n"
    "}\n"
    "$keyVer = [System.BitConverter]::ToUInt32($key, 8)\n"
    "if ($keyVer -eq 0) {\n"
    "    throw \"xorpad version mask is zero: $XorpadPath\"\n"
    "}\n"
    "\n"
    "$root = [System.IO.Path]::GetFullPath($SoundBankPath)\n"
    "if (-not (Test-Path -LiteralPath $root -PathType Container)) {\n"
    "    return\n"
    "}\n"
    "\n"
    "$encrypted = 0\n"
    "$already = 0\n"
    "foreach ($file in [System.IO.Directory]::EnumerateFiles($root, '*.bnk', [System.IO.SearchOption]::AllDirectories)) {\n"
    "    $fs = [System.IO.File]::Open($file, [System.IO.FileMode]::Open, [System.IO.FileAccess]::ReadWrite, [System.IO.FileShare]::None)\n"
    "    try {\n"
    "        if ($fs.Length -lt 24) {\n"
    "            continue\n"
    "        }\n"
    "        $n = [Math]::Min($key.Length, [int]$fs.Length)\n"
    "        $buf = New-Object byte[] $n\n"
    "        $read = $fs.Read($buf, 0, $n)\n"
    "        if ($read -lt 24) {\n"
    "            continue\n"
    "        }\n"
    "        if ($buf[0] -ne 0x42 -or $buf[1] -ne 0x4B -or $buf[2] -ne 0x48 -or $buf[3] -ne 0x44) {\n"
    "            continue\n"
    "        }\n"
    "        $rawVer = [System.BitConverter]::ToUInt32($buf, 8)\n"
    "        $encVer = $rawVer -bxor $keyVer\n"
    "        if ($rawVer -ge 1 -and $rawVer -le 0xFFF -and $encVer -gt 0xFFF) {\n"
    "            for ($i = 0; $i -lt $n; $i++) {\n"
    "                $buf[$i] = $buf[$i] -bxor $key[$i]\n"
    "            }\n"
    "            $fs.Position = 0\n"
    "            $fs.Write($buf, 0, $n)\n"
    "            $encrypted++\n"
    "        } elseif ($encVer -ge 1 -and $encVer -le 0xFFF) {\n"
    "            $already++\n"
    "        }\n"
    "    } finally {\n"
    "        $fs.Dispose()\n"
    "    }\n"
    "}\n"
    "Write-Output \"Encrypted $encrypted SoundBank(s) ($already already encrypted)\"\n";

const char* schema_version(ProjectVersion version) {
    return version == ProjectVersion::Wwise2023_1 ? "119" : "97";
}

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
    if (found != curves.end() && !found->curve.points.empty()) {
        return *found;
    }
    auto fallback = default_obs_occ(input, output);
    if (found != curves.end()) {
        fallback.enabled = false;
    }
    return fallback;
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

std::string project_document(const ProjectModel& model, ProjectVersion version) {
    const bool modern = version == ProjectVersion::Wwise2023_1;
    XmlElement document("WwiseDocument");
    document.attr("Type", "Project")
        .attr("SchemaVersion", schema_version(version))
        .attr("WwiseVersion", modern ? "v2023.1.4" : "v2019.2.9")
        .attr("WwiseBuild", modern ? "8496" : "7459");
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
    if (modern && model.maximum_filter_accumulation) {
        const std::int64_t behavior = *model.maximum_filter_accumulation ? 1 : 0;
        properties.add(property_xml({"FilterBehavior", PropType::Int16, behavior}));
    }
    if (names.front() != "English(US)") {
        properties.add(string_property("DefaultLanguage", names.front()));
    }
    properties.add(platform_string("ExternalSourcesInputPath", ""));
    properties.add(platform_string("ExternalSourcesOutputPath", "GeneratedSoundBanks\\Windows\\"));
    properties.add(string_property("SoundBankHeaderFilePath", "GeneratedSoundBanks\\"));
    properties.add(platform_string("SoundBankPaths", "GeneratedSoundBanks\\Windows\\"));
    const bool encrypt = !model.xorpad.empty();
    const std::string post_desc = modern ? (encrypt ? std::string(kEncryptDesc) : std::string())
                                         : (encrypt ? "Copy Streamed Files; " + std::string(kEncryptDesc)
                                                    : "Copy Streamed Files");
    const std::string post_cmd = modern ? (encrypt ? std::string(kEncryptCmd) : std::string())
                                        : (encrypt ? std::string(kCopyStreamedCmd) + "\n" + std::string(kEncryptCmd)
                                                   : std::string(kCopyStreamedCmd));
    properties.add(platform_string("SoundBankPostGenerateCustomCmdDescription", post_desc));
    properties.add(platform_string("SoundBankPostGenerateCustomCmdLines", post_cmd));
    properties.add(platform_string("SoundBankPreGenerateCustomCmdDescription", ""));
    properties.add(platform_string("SoundBankPreGenerateCustomCmdLines", ""));
    properties.add(string_property("WwiseVersionWhenCreated",
                                   modern ? "Branch=wwise_v2023.1|Build=8496|VersionName=v2023.1.4|Config=Release"
                                          : "Branch=wwise_v2019.2|Build=7459|VersionName=v2019.2.9|Config=Release"));

    if (!model.originals.empty()) {
        project.add("MiscSettings")
            .add("MiscSettingEntry")
            .attr("Name", "Originals")
            .text(wwiser::path_to_utf8(model.originals));
    }
    project.add(environmental_settings(model.obs_occ_curves));
    project.add("DefaultConversion")
        .attr("Name", "Default Conversion Settings")
        .attr("ID", model.default_conversion.text());

    XmlElement& folders = project.add("PhysicalFolderList");
    const auto add_folder = [&folders](const Category& category) {
        XmlElement& folder = folders.add("PhysicalFolder");
        folder.attr("Path", std::string(category.folder));
        folder.add("WorkUnit")
            .attr("Name", std::string(category.folder))
            .attr("ID", Guid::from_key(std::format("folder:{}", category.folder)).text())
            .attr("PersistMode", "Standalone");
    };
    for (const Category& category : kAllCategories) {
        add_folder(category);
        if (modern && category.folder == kMasterMixer.folder) {
            add_folder(kMetadata);
        }
    }
    return xml_document(document);
}

std::string work_unit_document(const WorkUnit& unit, ProjectVersion version) {
    XmlElement document("WwiseDocument");
    document.attr("Type", "WorkUnit").attr("ID", unit.id.text()).attr("SchemaVersion", schema_version(version));
    XmlElement& element = document.add(std::string(unit.category.section)).add("WorkUnit");
    element.attr("Name", unit.name).attr("ID", unit.id.text()).attr("PersistMode", "Standalone");
    if (!unit.objects.empty()) {
        XmlElement& children = element.add("ChildrenList");
        for (const ProjectObject& object : unit.objects) {
            auto xml = object.to_xml();
            if (version == ProjectVersion::Wwise2023_1) {
                write_2023_object(xml, unit.id.text());
            }
            children.add(std::move(xml));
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

void write_project_files(ProjectModel& model, const std::filesystem::path& folder, ProjectVersion version,
                         i18n::Language language) {
    const auto add_default = [&model](const Category& category) {
        const bool has_default = std::ranges::any_of(model.work_units, [&](const WorkUnit& unit) {
            return unit.category.folder == category.folder && unit.name == kDefaultWorkUnit;
        });
        if (!has_default) {
            const std::string name(kDefaultWorkUnit);
            model.work_units.push_back({category, name, work_unit_id(category, name), {}});
        }
    };
    for (const Category& category : kAllCategories) {
        add_default(category);
    }
    if (version == ProjectVersion::Wwise2023_1) {
        add_default(kMetadata);
    }
    write_text(folder / wwiser::utf8_to_path(model.name + ".wproj"), project_document(model, version), language);
    if (!model.xorpad.empty()) {
        write_project_file(folder / "Tools" / "xorpad.bin", model.xorpad, language);
        write_text(folder / "Tools" / "encrypt_banks.ps1", std::string(kEncryptBanksScript), language);
    }
    for (const WorkUnit& unit : model.work_units) {
        const auto file = folder / std::string(unit.category.folder) / wwiser::utf8_to_path(unit.name + ".wwu");
        write_text(file, work_unit_document(unit, version), language);
    }
}

}  // namespace wq::project
