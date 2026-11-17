#pragma once

#include "object_kinds.h"

#include <wwiser/node.h>
#include <wwiser/package.h>

#include <QString>

#include <cstddef>
#include <cstdint>
#include <optional>

// What is selected in the window: the property editor shows it, the contents
// its children. Pointers stay valid until the files change (Session::files_changed).

namespace wq::gui {

struct Target {
    enum class Kind : std::uint8_t {
        None,
        Folder,        // a folder of banks and packages: `title`
        Bank,          // `bank`
        Category,      // `category` of `bank`
        Object,        // `object`
        BankMedia,     // the .wem kept in `bank`
        BankStreamed,  // the .wem `bank` streams from packages and loose files
        LooseMedia,    // the separate .wem files
        Media,         // one .wem: `media`
        Package,       // `package`
        PackageTable,  // `table` of `package`
        PackageEntry,  // `entry` of `package`
    };

    Kind kind = Kind::None;
    QString title;
    const wwiser::Root* bank = nullptr;
    Category category = Category::Events;
    const wwiser::Object* object = nullptr;
    std::int64_t media = 0;
    std::size_t package = 0;
    wwiser::PackageTable table = wwiser::PackageTable::Sounds;
    std::optional<wwiser::PackageEntry> entry;

    static Target of_object(const wwiser::Object& object) {
        Target target;
        target.kind = Kind::Object;
        target.object = &object;
        target.bank = &object.root();
        return target;
    }
    // `bank`: the bank it is shown in, if any; a replacement takes the
    // copies of its language (media_actions::shown_in).
    static Target of_media(std::int64_t id, const wwiser::Root* bank = nullptr) {
        Target target;
        target.kind = Kind::Media;
        target.media = id;
        target.bank = bank;
        return target;
    }
};

}  // namespace wq::gui
