#include "core/version_compare.h"
#include "core/loader.h"
#include "core/node_text.h"
#include "core/name_bases.h"
#include "core/strings.h"
#include <wwiser/names.h>
#include <wwiser/bank_edit.h>
#include <wwiser/writer.h>
#include <wwiser/hierarchy.h>
#include <wwiser/finder.h>
#include <wwiser/value.h>
#include <deque>
#include <set>
#include <algorithm>
#include <array>
#include <fstream>
#include <sstream>
#include <map>
#include <stdexcept>
#include <tuple>

namespace wq {
namespace {
struct Digest {
    std::uint64_t hash = 14695981039346656037ull, size = 0;
    std::string links;
    void add(std::span<const std::uint8_t> bytes) {
        for (auto byte : bytes) hash = (hash ^ byte) * 1099511628211ull;
        size += bytes.size();
    }
    bool operator==(const Digest&) const = default;
};
using Key = std::tuple<CompareKind, std::string, std::string, std::string, std::string>;
using Index = std::map<Key, std::vector<Digest>>;
Digest digest(std::span<const std::uint8_t> bytes) {
    Digest d;
    d.add(bytes);
    return d;
}
Digest file_digest(const std::filesystem::path& path, CompareProgress& progress) {
    std::ifstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error("Cannot read " + wwiser::path_to_utf8(path));
    std::array<std::uint8_t, 65536> buffer;
    Digest d;
    while (!progress.stop && file.read(reinterpret_cast<char*>(buffer.data()), buffer.size())) d.add(buffer);
    if (!progress.stop) d.add(std::span(buffer).first(static_cast<std::size_t>(file.gcount())));
    if (!progress.stop && !file.eof()) throw std::runtime_error("Cannot read " + wwiser::path_to_utf8(path));
    return d;
}
void bank_index(Index& index, const wwiser::Root& root, const std::string& path, CompareProgress& progress) {
    if (root.error_count()) throw std::runtime_error("Incomplete bank: " + path);
    const auto language = std::to_string(root.lang());
    for (const auto* object : wwiser::hirc_items(root)) {
        if (progress.stop) return;
        const auto id = wwiser::Hierarchy::id(*object);
        if (!id) continue;
        const auto kind = wwiser::Hierarchy::is_event(*object) ? CompareKind::Event : CompareKind::Object;
        auto value = digest(wwiser::node_bytes(*object));
        const auto link = [&](const char* label, const char* field) {
            for (const auto* ref : wwiser::find_fields(*object, field))
                if (const auto linked = wwiser::as_int(ref->value()); linked && *linked)
                    value.links += std::string(label) + ": " + std::to_string(*linked) + "\n";
        };
        link("Parent", wwiser::Hierarchy::is_bus(*object) ? "OverrideBusId" : "DirectParentID");
        link("Child", "ulChildID");
        if (object->name() == "CAkDialogueEvent") link("Child", "audioNodeId");
        if (wwiser::Hierarchy::is_event(*object)) link("Action", "ulActionID");
        if (wwiser::Hierarchy::is_action(*object)) {
            link("Target", "idExt");
            link("Target", "ulTargetID");
        }
        for (const auto& source : wwiser::Hierarchy::sources(*object))
            value.links += "Media: " + std::to_string(source.source_id) + "\n";
        index[{kind, path, std::to_string(*id), language, std::string(object_kind(*object))}]
            .push_back(std::move(value));
    }
    for (const auto& entry : wwiser::bank_media(root)) {
        if (progress.stop) return;
        index[{CompareKind::Media, path, std::to_string(entry.id), language, "WEM"}]
            .push_back(digest(wwiser::media_bytes(root, entry)));
    }
}
Index scan(const std::vector<InputFile>& files, const std::filesystem::path& folder, CompareProgress& progress,
           wwiser::Names* names = nullptr) {
    Index index;
    for (const auto& input : files) {
        if (progress.stop) break;
        const auto path = wwiser::path_to_utf8(input.file.lexically_relative(folder));
        const auto kind = input.kind;
        if (kind == FileKind::Media) {
            index[{CompareKind::Media, path, wwiser::path_to_utf8(input.file.stem()), "", "WEM"}]
                .push_back(file_digest(input.file, progress));
        } else {
            index[{kind == FileKind::Bank ? CompareKind::Bank : CompareKind::Package, path, "", "", ""}]
                .push_back(file_digest(input.file, progress));
            if (progress.stop) break;
            if (kind == FileKind::Bank) {
                auto root = wwiser::parse_bank_file(input.file);
                if (names) {
                    const wwiser::Root* bank = root.get();
                    names->load_for_banks(std::span(&bank, 1), {}, {true, false});
                }
                bank_index(index, *root, path, progress);
            } else {
                auto package = wwiser::Package::open(input.file);
                for (const auto& entry : package.entries()) {
                    if (progress.stop) break;
                    const auto id = std::to_string(entry.id);
                    const auto language = std::to_string(entry.language_id);
                    auto bytes = package.bytes(entry);
                    if (entry.table == wwiser::PackageTable::Banks) {
                        const auto bank_path = path + "/" + language + "/" + id + ".bnk";
                        index[{CompareKind::Bank, bank_path, id, language, ""}].push_back(digest(bytes));
                        wwiser::ParseOptions options;
                        options.xorpad = find_xorpad(input.file.parent_path());
                        auto root = wwiser::parse_bank(std::move(bytes), id + ".bnk", path, options);
                        if (names) {
                            const wwiser::Root* bank = root.get();
                            names->load_for_banks(std::span(&bank, 1), {}, {true, false});
                        }
                        bank_index(index, *root, bank_path, progress);
                    } else {
                        index[{CompareKind::Media, path, id, language,
                               entry.table == wwiser::PackageTable::Sounds ? "WEM" : "External"}]
                            .push_back(digest(bytes));
                    }
                }
            }
        }
        ++progress.done;
    }
    for (auto& [key, values] : index) {
        std::ranges::sort(values, {}, [](const Digest& d) { return std::tie(d.hash, d.size, d.links); });
    }
    return index;
}
std::uint64_t size(const std::vector<Digest>& values) {
    std::uint64_t total = 0;
    for (const auto& d : values) total += d.size;
    return total;
}
}
std::vector<std::uint8_t> comparison_media(const std::filesystem::path& folder, const VersionChange& change) {
    const auto file = folder / wwiser::utf8_to_path(change.file);
    if (change.kind != CompareKind::Media || change.name != "WEM") throw std::runtime_error("Not WEM media");
    const auto ext = lowercase(wwiser::path_to_utf8(file.extension()));
    if (ext == ".wem" && std::filesystem::is_regular_file(file)) {
        std::ifstream in(file, std::ios::binary);
        if (!in) throw std::runtime_error("Cannot read " + change.file);
        return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    }
    if (ext == ".pck") {
        auto package = wwiser::Package::open(file);
        const wwiser::PackageEntry* found = nullptr;
        for (const auto& entry : package.entries()) {
            if (entry.table != wwiser::PackageTable::Sounds || std::to_string(entry.id) != change.id ||
                std::to_string(entry.language_id) != change.language) continue;
            if (found) throw std::runtime_error("Ambiguous WEM ID");
            found = &entry;
        }
        if (found) return package.bytes(*found);
    } else {
        auto root = [&] {
            if (std::filesystem::is_regular_file(file)) return wwiser::parse_bank_file(file);
            const auto package_file = file.parent_path().parent_path();
            auto package = wwiser::Package::open(package_file);
            for (const auto& entry : package.entries()) {
                if (entry.table != wwiser::PackageTable::Banks ||
                    std::to_string(entry.id) != wwiser::path_to_utf8(file.stem()) ||
                    std::to_string(entry.language_id) != wwiser::path_to_utf8(file.parent_path().filename())) continue;
                wwiser::ParseOptions options;
                options.xorpad = find_xorpad(package_file.parent_path());
                return wwiser::parse_bank(package.bytes(entry), wwiser::path_to_utf8(file.filename()),
                                          wwiser::path_to_utf8(package_file), options);
            }
            throw std::runtime_error("Bank not found: " + change.file);
        }();
        std::vector<std::uint8_t> bytes;
        bool found = false;
        for (const auto& entry : wwiser::bank_media(*root)) if (std::to_string(entry.id) == change.id) {
            if (found) throw std::runtime_error("Ambiguous WEM ID");
            found = true;
            bytes = wwiser::media_bytes(*root, entry);
        }
        if (found) return bytes;
    }
    throw std::runtime_error("WEM not found: " + change.file);
}
std::vector<CompareField> compare_fields(const std::filesystem::path& old_folder,
                                        const std::filesystem::path& new_folder, const VersionChange& change) {
    const auto load = [&](const std::filesystem::path& folder) {
        const auto relative = wwiser::utf8_to_path(change.file);
        auto file = folder / relative;
        if (std::filesystem::is_regular_file(file)) return wwiser::parse_bank_file(file);
        const auto package_file = file.parent_path().parent_path();
        auto package = wwiser::Package::open(package_file);
        for (const auto& entry : package.entries()) {
            if (entry.table == wwiser::PackageTable::Banks &&
                std::to_string(entry.language_id) == wwiser::path_to_utf8(file.parent_path().filename()) &&
                std::to_string(entry.id) == wwiser::path_to_utf8(file.stem())) {
                wwiser::ParseOptions options;
                options.xorpad = find_xorpad(package_file.parent_path());
                return wwiser::parse_bank(package.bytes(entry), wwiser::path_to_utf8(file.filename()),
                                          wwiser::path_to_utf8(package_file), options);
            }
        }
        throw std::runtime_error("Bank not found: " + change.file);
    };
    const auto select = [&](const wwiser::Root& root) -> const wwiser::Node* {
        if (root.error_count()) throw std::runtime_error("Incomplete bank: " + change.file);
        if (change.kind == CompareKind::Bank) return &root;
        const wwiser::Object* found = nullptr;
        for (const auto* object : wwiser::hirc_items(root)) {
            const auto id = wwiser::Hierarchy::id(*object);
            if (id && std::to_string(*id) == change.id && object_kind(*object) == change.name) {
                if (found) throw std::runtime_error("Ambiguous HIRC ID: " + change.id);
                found = object;
            }
        }
        if (!found) throw std::runtime_error("HIRC object not found: " + change.id);
        return found;
    };
    auto old_root = change.change == CompareChange::Added ? nullptr : load(old_folder);
    auto new_root = change.change == CompareChange::Removed ? nullptr : load(new_folder);
    const auto walk = [&](auto&& self, const wwiser::Node* a, const wwiser::Node* b) -> std::vector<CompareField> {
        using NodeKey = std::pair<std::string, std::size_t>;
        std::map<NodeKey, const wwiser::Node*> right;
        std::map<std::string, std::size_t> counts;
        std::vector<NodeKey> order;
        if (b) for (const auto* child : b->children()) {
            std::string name(child->name());
            NodeKey key{name, counts[name]++};
            right.emplace(key, child);
            order.push_back(key);
        }
        counts.clear();
        std::vector<CompareField> rows;
        const auto append = [&](const wwiser::Node* x, const wwiser::Node* y, const NodeKey& key) {
            CompareField row;
            row.name = key.first;
            if (key.second) row.name += " #" + std::to_string(key.second + 1);
            const auto value = [](const wwiser::Node* node) {
                return node && node->kind() == wwiser::NodeKind::Field
                    ? wwiser::python_str(static_cast<const wwiser::Field&>(*node).value()) : std::string{};
            };
            row.old_value = value(x);
            row.new_value = value(y);
            row.children = self(self, x, y);
            const bool field_changed = x && y && x->kind() == wwiser::NodeKind::Field &&
                y->kind() == wwiser::NodeKind::Field &&
                static_cast<const wwiser::Field&>(*x).value() != static_cast<const wwiser::Field&>(*y).value();
            row.change = !x ? CompareChange::Added : !y ? CompareChange::Removed :
                (x->kind() != y->kind() || field_changed || row.old_value != row.new_value ||
                 std::ranges::any_of(row.children, [](const auto& child) { return child.change != CompareChange::Unchanged; }))
                ? CompareChange::Modified : CompareChange::Unchanged;
            rows.push_back(std::move(row));
        };
        if (a) for (const auto* child : a->children()) {
            std::string name(child->name());
            NodeKey key{name, counts[name]++};
            const auto it = right.find(key);
            append(child, it == right.end() ? nullptr : it->second, key);
            if (it != right.end()) right.erase(it);
        }
        for (const auto& key : order) if (const auto it = right.find(key); it != right.end())
            append(nullptr, it->second, key);
        return rows;
    };
    return walk(walk, old_root ? select(*old_root) : nullptr, new_root ? select(*new_root) : nullptr);
}
VersionComparison compare_versions(const std::filesystem::path& old_folder,
                                   const std::filesystem::path& new_folder, CompareProgress& progress,
                                   std::span<const std::filesystem::path> bases) {
    const auto old_files = collect_inputs(std::span(&old_folder, 1));
    const auto new_files = collect_inputs(std::span(&new_folder, 1));
    if (old_files.empty() || new_files.empty()) throw std::runtime_error("No audio files in one of the folders");
    progress.total = old_files.size() + new_files.size();
    wwiser::Names old_names, new_names;
    for (auto* names : {&old_names, &new_names}) {
        names->set_fuzzy(false);
        names->set_unescape_json(true);
    }
    auto old = scan(old_files, old_folder, progress, &old_names);
    if (progress.stop) return {};
    auto current = scan(new_files, new_folder, progress, &new_names);
    for (const auto& file : bases) {
        if (progress.stop) return {};
        const auto base = read_name_base(file);
        add_name_base(old_names, base);
        add_name_base(new_names, base);
    }
    VersionComparison result;
    if (progress.stop) return result;
    const auto append = [&](const Key& key, CompareChange change, const std::vector<Digest>& before, const std::vector<Digest>& after) {
        const auto& [kind, file, id, language, name] = key;
        const auto links = [](const std::vector<Digest>& values) {
            std::string out;
            for (const auto& value : values) out += value.links;
            return out;
        };
        VersionChange row{kind, change, file, name, id, language, size(before), size(after), links(before), links(after)};
        if (kind == CompareKind::Object || kind == CompareKind::Event || kind == CompareKind::Bank) result.hierarchy.push_back(row);
        result.changes.push_back(std::move(row));
    };
    for (const auto& [key, values] : old) {
        if (progress.stop) return {};
        const auto it = current.find(key);
        if (it == current.end()) append(key, CompareChange::Removed, values, {});
        else if (values != it->second) append(key, CompareChange::Modified, values, it->second);
        else {
            const auto& [kind, file, id, language, name] = key;
            if (kind == CompareKind::Object || kind == CompareKind::Event || kind == CompareKind::Bank) {
                std::string links;
                for (const auto& value : values) links += value.links;
                result.hierarchy.push_back({kind, CompareChange::Unchanged, file, name, id, language,
                                            size(values), size(values), links, links});
            }
        }
    }
    for (const auto& [key, values] : current) {
        if (progress.stop) return {};
        if (!old.contains(key)) append(key, CompareChange::Added, {}, values);
    }
    // Only identify moves when the identity is unique in both complete indexes.
    using Identity = std::tuple<CompareKind, std::string, std::string, std::string>;
    std::map<Identity, std::vector<const Key*>> old_ids, new_ids;
    const auto identity = [](const Key& key) {
        return Identity{std::get<0>(key), std::get<2>(key), std::get<3>(key), std::get<4>(key)};
    };
    const auto index_ids = [&](const Index& index, auto& ids) {
        for (const auto& [key, values] : index)
            if ((std::get<0>(key) == CompareKind::Object || std::get<0>(key) == CompareKind::Event))
                for (std::size_t i = 0; i < values.size(); ++i) ids[identity(key)].push_back(&key);
    };
    index_ids(old, old_ids);
    index_ids(current, new_ids);
    for (auto* rows : {&result.changes, &result.hierarchy})
        for (auto& row : *rows) {
            if (row.change != CompareChange::Added && row.change != CompareChange::Removed) continue;
            const Identity id{row.kind, row.id, row.language, row.name};
            const auto a = old_ids.find(id), b = new_ids.find(id);
            if (a == old_ids.end() || b == new_ids.end() || a->second.size() != 1 || b->second.size() != 1) continue;
            const auto& from = std::get<1>(*a->second.front());
            const auto& to = std::get<1>(*b->second.front());
            if (from != to) { row.moved_from = from; row.moved_to = to; }
        }
    // Resolve each version independently. Never choose an arbitrary duplicate.
    const auto affected = [&](const Index& side, const Index& other) {
        std::map<std::string, std::vector<const Key*>> ids;
        std::map<const Key*, std::vector<const Key*>> reverse;
        std::set<const Key*> dirty;
        std::deque<const Key*> pending;
        for (const auto& [key, values] : side) {
            const auto& [kind, file, id, language, name] = key;
            if (kind == CompareKind::Object || kind == CompareKind::Event || kind == CompareKind::Media)
                ids[id].push_back(&key);
            const auto it = other.find(key);
            if (it == other.end() || it->second != values) {
                dirty.insert(&key);
                pending.push_back(&key);
            }
        }
        for (const auto& [key, values] : side) {
            if (progress.stop) break;
            const auto& [kind, file, id, language, name] = key;
            if (kind != CompareKind::Object && kind != CompareKind::Event) continue;
            for (const auto& value : values) {
                std::istringstream links(value.links);
                std::string line;
                while (std::getline(links, line)) {
                    const auto pos = line.find(": ");
                    if (pos == std::string::npos) continue;
                    const auto role = line.substr(0, pos);
                    if (role != "Child" && role != "Action" && role != "Target" && role != "Media" && role != "Parent") continue;
                    const auto found = ids.find(line.substr(pos + 2));
                    if (found == ids.end()) continue;
                    const Key* best = nullptr;
                    int rank = -1;
                    bool ambiguous = false;
                    for (const auto* candidate : found->second) {
                        const auto& [ck, cf, ci, cl, cn] = *candidate;
                        if ((role == "Media") != (ck == CompareKind::Media)) continue;
                        if (role == "Action" && !cn.starts_with("Action")) continue;
                        if (cl != language && cl != "0" && cl != "393239870" && !cl.empty()) continue;
                        const int score = (cf == file ? 2 : 0) + (cl == language ? 1 : 0);
                        if (score > rank) { best = candidate; rank = score; ambiguous = false; }
                        else if (score == rank) ambiguous = true;
                    }
                    if (best && !ambiguous && side.at(*best).size() == 1) {
                        if (role == "Parent") reverse[&key].push_back(best);
                        else reverse[best].push_back(&key);
                    }
                }
            }
        }
        while (!pending.empty() && !progress.stop) {
            const auto* key = pending.front();
            pending.pop_front();
            const auto it = reverse.find(key);
            if (it == reverse.end()) continue;
            for (const auto* dependent : it->second)
                if (dirty.insert(dependent).second) pending.push_back(dependent);
        }
        std::set<Key> events;
        for (const auto* key : dirty)
            if (std::get<0>(*key) == CompareKind::Event) events.insert(*key);
        return events;
    };
    const auto old_affected = affected(old, current);
    const auto new_affected = affected(current, old);
    for (auto& row : result.hierarchy) {
        if (row.kind != CompareKind::Event || row.change != CompareChange::Unchanged) continue;
        const Key key{row.kind, row.file, row.id, row.language, row.name};
        if (!old_affected.contains(key) && !new_affected.contains(key)) continue;
        row.change = CompareChange::Modified;
        row.indirect = true;
        result.changes.push_back(row);
    }
    const auto resolve_name = [](const wwiser::Names& names, const std::string& id) -> std::string {
        if (id.empty() || id.find_first_not_of("0123456789") != std::string::npos || id.size() > 10) return {};
        const auto* row = names.row(std::stoll(id));
        if (!row) return {};
        if (row->guidname) return *row->guidname;
        if (row->hashname) return *row->hashname;
        return {};
    };
    for (auto* rows : {&result.changes, &result.hierarchy})
        for (auto& row : *rows) {
            if (row.change != CompareChange::Added) row.old_name = resolve_name(old_names, row.id);
            if (row.change != CompareChange::Removed) row.new_name = resolve_name(new_names, row.id);
        }
    return result;
}
}
