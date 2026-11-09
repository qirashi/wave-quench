#pragma once

#include "core/workspace.h"

#include <QStringList>

#include <optional>

class QWidget;

// Before sounds are added to a container: the files, where their .wem go
// (the bank, the bank and a package, a package only) and, in a Switch
// container, the switch that plays them. What the kind of container does
// with them is said there.

namespace wwgui {

struct NewSounds {
    QStringList files;
    wwtools::Workspace::VariantOptions options;
};

// `like` is the sound the new ones copy; `files` are shown first (dropped
// or chosen before). None if the window is closed.
std::optional<NewSounds> choose_new_sounds(QWidget* parent, const wwtools::Workspace& workspace,
                                           const wwiser::Object& container, const wwiser::Object& like,
                                           const QStringList& files);

// "switch name" or its id.
QString switch_name(const wwtools::SwitchGroup& group);

}  // namespace wwgui
