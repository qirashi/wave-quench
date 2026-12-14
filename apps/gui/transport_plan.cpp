#include "transport.h"
#include "transport_parts.h"

#include "application.h"
#include "buttons.h"
#include "gui_text.h"
#include "qt_text.h"
#include "session.h"
#include "style.h"

#include "audio/decoder.h"
#include "core/node_text.h"
#include "icons/icons.h"

#include <QComboBox>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QSlider>
#include <QTimer>
#include <QToolButton>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <cmath>

namespace wq::gui {
namespace {

// On the row of a game parameter: its id; on its slider: the range.
constexpr const char* kParameterProperty = "parameter";
constexpr const char* kMinProperty = "min";
constexpr const char* kMaxProperty = "max";

QString value_name(const wwiser::Field& field) {
    const auto name = wq::id_name(field);
    return name.empty() ? QStringLiteral("#%1").arg(field.int_value()) : qs(name);
}

}  // namespace

QString Transport::id_text(std::int64_t id) const {
    return named_id(session_.workspace().names(), id);
}

void Transport::add_row(QWidget* row) {
    auto* item = new QListWidgetItem(plan_);
    item->setSizeHint(QSize(0, row->sizeHint().height()));
    // The list makes a row as wide as its widest line: kept to what is seen.
    row->setMaximumWidth(plan_->viewport()->width());
    plan_->setItemWidget(item, row);
}

bool Transport::eventFilter(QObject* watched, QEvent* event) {
    if (watched == filter_track_ && event->type() == QEvent::Resize) {
        layout_filters();
    }
    if (watched == plan_->viewport() && event->type() == QEvent::Resize) {
        for (int i = 0; i < plan_->count(); ++i) {
            if (QWidget* row = plan_->itemWidget(plan_->item(i))) {
                row->setMaximumWidth(plan_->viewport()->width());
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}

// A switch or state group: its values to choose, the default first.
QWidget* Transport::group_row(const wq::GroupUse& group) {
    auto* row = new QWidget;
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(2, 1, 2, 1);
    layout->setSpacing(6);
    const QFont small = scaled_font(font(), 0.9);
    auto* label = new ElidedLabel(row);
    label->setFont(small);
    label->set_full_text(
        tx(group.state ? Text::TransportGroupState : Text::TransportGroupSwitch).arg(id_text(group.id)));
    auto* values = new QComboBox(row);
    values->setFont(small);
    values->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    values->setMinimumContentsLength(6);
    values->addItem(tx(Text::TransportGroupDefault));
    for (const auto& value : group.values) {
        QString text = id_text(value.id);
        // Without a name the value is told by what it plays.
        if (text.startsWith(QLatin1Char('#')) && value.plays && !wq::object_name(*value.plays).empty()) {
            text += QStringLiteral(" · ") + object_title(*value.plays);
        }
        values->addItem(text, QVariant::fromValue<qlonglong>(value.id));
    }
    if (group.value) {
        int index = values->findData(QVariant::fromValue<qlonglong>(*group.value));
        if (index < 0) {
            values->addItem(id_text(*group.value), QVariant::fromValue<qlonglong>(*group.value));
            index = values->count() - 1;
        }
        values->setCurrentIndex(index);
    }
    const QString tip = group.set_by_event
                            ? tx(Text::TransportSetByEvent)
                            : tx(group.state ? Text::TransportGroupStateTip : Text::TransportGroupSwitchTip);
    row->setToolTip(tip);
    values->setToolTip(tip);
    values->setEnabled(!group.set_by_event);
    connect(values, &QComboBox::activated, this, [this, values, state = group.state, id = group.id](int index) {
        const QVariant data = values->itemData(index);
        choose_group(state, id, data.isValid() ? std::optional<std::int64_t>(data.toLongLong()) : std::nullopt);
    });
    layout->addWidget(label, 1);
    layout->addWidget(values, 1);
    return row;
}

// A game parameter: a slider over the range of its curves.
QWidget* Transport::parameter_row(const wq::ParameterUse& parameter) {
    constexpr int kSteps = 1000;
    const double min = parameter.min;
    const double max = parameter.max > parameter.min ? parameter.max : parameter.min + 100;
    auto* row = new QWidget;
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(2, 1, 2, 1);
    layout->setSpacing(6);
    const QFont small = scaled_font(font(), 0.9);
    auto* label = new ElidedLabel(row);
    label->setFont(small);
    label->set_full_text(id_text(parameter.id));
    auto* slider = new QSlider(Qt::Horizontal, row);
    slider->setRange(0, kSteps);
    row->setProperty(kParameterProperty, QVariant::fromValue(static_cast<qlonglong>(parameter.id)));
    slider->setProperty(kMinProperty, min);
    slider->setProperty(kMaxProperty, max);
    const auto position = [=](double value) {
        return static_cast<int>(std::lround(std::clamp((value - min) / (max - min), 0.0, 1.0) * kSteps));
    };
    const auto value_at = [=](int step) { return min + (max - min) * step / kSteps; };
    slider->setValue(position(parameter.value));
    auto* value = new QLabel(QString::number(parameter.value, 'g', 4), row);
    value->setFont(small);
    value->setObjectName(QStringLiteral("muted"));
    value->setMinimumWidth(value->fontMetrics().horizontalAdvance(QStringLiteral("-0000.0")));
    value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    const QString tip = parameter.set_by_event
                            ? tx(Text::TransportSetByEvent)
                            : QStringLiteral("%1\n%2 … %3").arg(tx(Text::TransportParameterTip)).arg(min).arg(max);
    row->setToolTip(tip);
    slider->setToolTip(tip);
    slider->setEnabled(!parameter.set_by_event);
    // Heard while it is dragged.
    connect(slider, &QSlider::valueChanged, this, [this, value, value_at, id = parameter.id](int step) {
        const double x = value_at(step);
        value->setText(QString::number(x, 'g', 4));
        choose_parameter(id, x);
    });
    slider->setMinimumWidth(40);
    layout->addWidget(label, 1);
    layout->addWidget(slider, 1);
    layout->addWidget(value);
    return row;
}

void Transport::show_parameter(std::int64_t parameter, double value) {
    for (int i = 0; i < plan_->count(); ++i) {
        QWidget* row = plan_->itemWidget(plan_->item(i));
        const QVariant id = row ? row->property(kParameterProperty) : QVariant();
        if (!id.isValid() || id.toLongLong() != parameter) {
            continue;
        }
        auto* slider = row->findChild<QSlider*>();
        const auto labels = row->findChildren<QLabel*>();
        if (!slider || labels.isEmpty()) {
            continue;
        }
        const double min = slider->property(kMinProperty).toDouble();
        const double max = slider->property(kMaxProperty).toDouble();
        const QSignalBlocker block(slider);  // the value is taken already
        slider->setValue(
            static_cast<int>(std::lround(std::clamp((value - min) / (max - min), 0.0, 1.0) * slider->maximum())));
        labels.back()->setText(QString::number(value, 'g', 4));
    }
}

// The switch, state and game parameter rows the pick asks for, then those
// the event sets for the game without playing by them.
std::vector<Transport::Control> Transport::way_controls() const {
    const auto& pick = choice_->pick;
    std::vector<Control> controls(pick.groups.begin(), pick.groups.end());
    const auto set_groups = [&](const auto& values, bool state) {
        for (const auto& [id, value] : values) {
            if (std::ranges::none_of(pick.groups, [&](const auto& g) { return g.state == state && g.id == id; })) {
                controls.emplace_back(wq::GroupUse{state, id, value, true, {}});
            }
        }
    };
    set_groups(pick.set.states, true);
    set_groups(pick.set.switches, false);
    controls.insert(controls.end(), pick.parameters.begin(), pick.parameters.end());
    for (const auto& [id, value] : pick.set.parameters) {
        if (std::ranges::none_of(pick.parameters, [id](const auto& p) { return p.id == id; })) {
            controls.emplace_back(wq::ParameterUse{id, value, value, value, true});
        }
    }
    for (const auto trigger : pick.triggers) {
        controls.emplace_back(TriggerUse{trigger});
    }
    return controls;
}

// A trigger of the stingers: a button that posts it while the music plays.
QWidget* Transport::trigger_row(const TriggerUse& trigger) {
    auto* row = new QWidget;
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(2, 1, 2, 1);
    layout->setSpacing(6);
    const QFont small = scaled_font(font(), 0.9);
    auto* label = new ElidedLabel(row);
    label->setFont(small);
    label->set_full_text(tx(Text::TransportTrigger).arg(id_text(trigger.id)));
    auto* post = new QToolButton(row);
    post->setFont(small);
    post->setText(tx(Text::TransportTriggerPost));
    localized(row, Text::TransportTriggerTip, &QWidget::setToolTip);
    localized(post, Text::TransportTriggerTip, &QWidget::setToolTip);
    connect(post, &QToolButton::clicked, this, [this, id = trigger.id] { post_trigger(id); });
    layout->addWidget(label, 1);
    layout->addWidget(post);
    return row;
}

// The row shown for one already shows the other: a value the user chooses is
// in the row itself, one the event sets is not.
bool Transport::same_control(const Control& a, const Control& b) {
    if (const auto* x = std::get_if<TriggerUse>(&a)) {
        const auto* y = std::get_if<TriggerUse>(&b);
        return y && x->id == y->id;
    }
    if (const auto* x = std::get_if<wq::GroupUse>(&a)) {
        const auto* y = std::get_if<wq::GroupUse>(&b);
        const auto value_id = [](const wq::GroupUse::Value& value) { return value.id; };
        return y && x->state == y->state && x->id == y->id && x->set_by_event == y->set_by_event &&
               (!x->set_by_event || x->value == y->value) &&
               std::ranges::equal(x->values, y->values, {}, value_id, value_id);
    }
    const auto& x = std::get<wq::ParameterUse>(a);
    const auto* y = std::get_if<wq::ParameterUse>(&b);
    return y && x.id == y->id && x.min == y->min && x.max == y->max && x.set_by_event == y->set_by_event &&
           (!x.set_by_event || x.value == y->value);
}

bool Transport::same_row(const ControlRow& a, const ControlRow& b) {
    return same_control(a.control, b.control);
}

// The rows shown for the same event stay where they are: a game parameter
// moved may take the pick to another child of a switch, and the groups of
// the old one would go away under the mouse. What the pick no longer goes by
// stays idle; the values and ranges seen are kept.
std::vector<Transport::ControlRow> Transport::kept_controls(std::vector<Control> now) const {
    const auto same_key = [](const Control& a, const Control& b) {
        if (a.index() != b.index()) {
            return false;
        }
        if (const auto* x = std::get_if<wq::GroupUse>(&a)) {
            const auto& y = std::get<wq::GroupUse>(b);
            return x->state == y.state && x->id == y.id;
        }
        if (const auto* x = std::get_if<wq::ParameterUse>(&a)) {
            return x->id == std::get<wq::ParameterUse>(b).id;
        }
        return std::get<TriggerUse>(a).id == std::get<TriggerUse>(b).id;
    };
    std::vector<ControlRow> rows;
    for (const ControlRow& old : controls_) {
        const auto found = std::ranges::find_if(now, [&](const Control& c) { return same_key(c, old.control); });
        if (found == now.end()) {
            rows.push_back({old.control, true});
            continue;
        }
        Control control = std::move(*found);
        now.erase(found);
        if (auto* group = std::get_if<wq::GroupUse>(&control)) {
            auto values = std::get<wq::GroupUse>(old.control).values;
            for (const auto& value : group->values) {
                if (std::ranges::find(values, value.id, &wq::GroupUse::Value::id) == values.end()) {
                    values.push_back(value);
                }
            }
            group->values = std::move(values);
        } else if (auto* parameter = std::get_if<wq::ParameterUse>(&control)) {
            const auto& seen = std::get<wq::ParameterUse>(old.control);
            parameter->min = std::min(parameter->min, seen.min);
            parameter->max = std::max(parameter->max, seen.max);
        }
        rows.push_back({std::move(control), false});
    }
    for (auto& control : now) {
        rows.push_back({std::move(control), false});
    }
    return rows;
}

QWidget* Transport::control_row(const ControlRow& row) {
    QWidget* widget = nullptr;
    if (const auto* group = std::get_if<wq::GroupUse>(&row.control)) {
        widget = group_row(*group);
    } else if (const auto* trigger = std::get_if<TriggerUse>(&row.control)) {
        widget = trigger_row(*trigger);
    } else {
        widget = parameter_row(std::get<wq::ParameterUse>(row.control));
    }
    widget->setProperty("tip", widget->toolTip());
    show_row_state(widget, row);
    return widget;
}

// An idle row is grey, with why in its tool tip; a switch on a game
// parameter shows the value the parameter gives it now.
void Transport::show_row_state(QWidget* widget, const ControlRow& row) {
    for (auto* label : widget->findChildren<QLabel*>()) {
        if (dynamic_cast<ElidedLabel*>(label)) {
            label->setEnabled(!row.idle);
        }
    }
    const QString base = widget->property("tip").toString();
    const QString tip = row.idle ? tx(Text::TransportNotOnTheWayNow) + QStringLiteral("\n\n") + base : base;
    widget->setToolTip(tip);
    for (auto* input : widget->findChildren<QWidget*>()) {
        if (qobject_cast<QComboBox*>(input) || qobject_cast<QSlider*>(input) || qobject_cast<QToolButton*>(input)) {
            input->setToolTip(tip);
        }
    }
    const auto* group = std::get_if<wq::GroupUse>(&row.control);
    auto* values = widget->findChild<QComboBox*>();
    if (group && values && !row.idle) {
        const int index = group->value ? values->findData(QVariant::fromValue<qlonglong>(*group->value)) : 0;
        if (index >= 0 && index != values->currentIndex()) {
            const QSignalBlocker block(values);
            values->setCurrentIndex(index);
        }
    }
}

// How the sound was picked: a switch with its values to choose, a line for
// each container on the way. Disabled when there is nothing to show. The rows
// to choose in stay while the event picks again with the same of them: a
// slider or a list being used isn't replaced under the mouse.
void Transport::show_way() {
    const wwiser::Object* start = choice_ ? choice_->start : nullptr;
    std::vector<ControlRow> controls;
    if (start == controls_start_) {
        controls = kept_controls(start ? way_controls() : std::vector<Control>{});
    } else if (start) {
        for (auto& control : way_controls()) {
            controls.push_back({std::move(control), false});
        }
    }
    if (start == controls_start_ && std::ranges::equal(controls, controls_, same_row)) {
        while (plan_->count() > static_cast<int>(controls.size())) {
            delete plan_->takeItem(plan_->count() - 1);
        }
        for (std::size_t i = 0; i < controls.size(); ++i) {
            show_row_state(plan_->itemWidget(plan_->item(static_cast<int>(i))), controls[i]);
        }
    } else {
        plan_->clear();
        for (const auto& control : controls) {
            add_row(control_row(control));
        }
    }
    controls_ = std::move(controls);
    controls_start_ = start;
    if (start) {
        add_way_lines();
    }
    plan_->doItemsLayout();  // the rows in their places now, not over the old ones
    plan_panel_->setEnabled(plan_->count() > 0);
    filter_plan();
}

void Transport::filter_plan() {
    for (int i = 0; i < plan_->count(); ++i) {
        PlanFilter category = PlanFilter::Plan;
        if (static_cast<std::size_t>(i) < controls_.size()) {
            const auto& control = controls_[i].control;
            if (const auto* group = std::get_if<wq::GroupUse>(&control)) {
                category = group->state ? PlanFilter::States : PlanFilter::Switches;
            } else if (std::holds_alternative<wq::ParameterUse>(control)) {
                category = PlanFilter::Rtpcs;
            } else {
                category = PlanFilter::Triggers;
            }
        }
        plan_->item(i)->setHidden(plan_filter_ != PlanFilter::All && plan_filter_ != category);
    }
}

void Transport::add_way_lines() {
    using Way = wq::PickStep::Way;
    for (const auto& step : choice_->pick.steps) {
        const QString title = object_title(*step.container);
        if (step.way == Way::MusicSwitch) {
            const QString plays = step.plays ? object_title(*step.plays) : tx(Text::TransportMusicSilence);
            auto* item =
                new QListWidgetItem(object_icon(*step.container), tx(Text::TransportStepMusicSwitch).arg(title, plays));
            item->setForeground(colors::muted());
            plan_->addItem(item);
            continue;
        }
        if (step.way != Way::Switch) {
            const Text text = step.way == Way::Random       ? Text::TransportStepRandom
                              : step.way == Way::Shuffle    ? Text::TransportStepShuffle
                              : step.way == Way::Sequence   ? Text::TransportStepSequence
                              : step.way == Way::Continuous ? Text::TransportStepContinuous
                              : step.way == Way::Playlist   ? Text::TransportStepPlaylist
                              : step.way == Way::Together   ? Text::TransportStepTogether
                                                            : Text::TransportStepBlend;
            const bool counted = step.way == Way::Continuous || step.way == Way::Playlist ||
                                 step.way == Way::Together || step.way == Way::Blend;
            auto* item =
                new QListWidgetItem(object_icon(*step.container),
                                    tx(text).arg(title).arg(counted ? step.index : step.index + 1).arg(step.count));
            item->setForeground(colors::muted());
            plan_->addItem(item);
            continue;
        }
        // The value is chosen in its group above: a line only where it tells
        // more, the default the container plays or a value that plays nothing.
        const bool plays_nothing = step.index >= step.values.size();
        const auto group = std::ranges::find_if(choice_->pick.groups, [&](const wq::GroupUse& use) {
            return use.state == step.state && use.id == step.group;
        });
        if (!plays_nothing && group != choice_->pick.groups.end() && group->value == step.value) {
            continue;
        }
        QString value = step.index < step.values.size() ? value_name(*step.values[step.index]) : id_text(step.value);
        if (value.startsWith(QLatin1Char('#'))) {
            value = id_text(step.value);
        }
        if (plays_nothing) {
            value = tx(Text::TransportSwitchPlaysNothing).arg(value);
        }
        auto* item =
            new QListWidgetItem(object_icon(*step.container), tx(Text::TransportSwitchValue).arg(title, value));
        item->setForeground(colors::muted());
        plan_->addItem(item);
    }
    add_transition_lines();
    auto voices = choice_->pick.voices;
    std::ranges::stable_sort(voices, {}, &wq::Voice::start);
    for (const auto& voice : voices) {
        QStringList parts{tx(Text::TransportVoice)
                              .arg(time_text(voice.start))
                              .arg(voice.media.source_id)
                              .arg(object_title(*voice.sound))};
        if (std::abs(voice.volume_db) >= 0.05) {
            parts << tx(Text::TransportVoiceVolume).arg(QString::number(voice.volume_db, 'f', 1));
        }
        if (std::abs(voice.pitch_cents) >= 0.5) {
            parts << tx(Text::TransportVoicePitch).arg(std::lround(voice.pitch_cents));
        }
        if (voice.infinite) {
            parts << tx(Text::TransportVoiceLoopsForever);
        } else if (voice.plays > 1) {
            parts << tx(Text::TransportVoiceLoops).arg(voice.plays);
        }
        if (voice.fade_in > 0) {
            parts << tx(Text::TransportVoiceFadeIn).arg(QString::number(voice.fade_in, 'f', 2));
        }
        const QString text = parts.join(QStringLiteral(" · "));
        auto* item = new QListWidgetItem(media_icon(), text);
        item->setToolTip(text);
        plan_->addItem(item);
    }
}

// The changes of the music: a switch going over to another object, a stinger.
void Transport::add_transition_lines() {
    const auto title = [](const wwiser::Object* object) {
        return object ? object_title(*object) : tx(Text::TransportMusicSilence);
    };
    for (const auto& transition : choice_->pick.transitions) {
        const QString text = transition.trigger != 0
                                 ? tx(Text::TransportStinger)
                                       .arg(time_text(transition.at), id_text(transition.trigger), title(transition.to))
                                 : tx(Text::TransportTransition)
                                       .arg(time_text(transition.at), title(transition.from), title(transition.to));
        const wwiser::Object* icon_of = transition.container ? transition.container : transition.to;
        auto* item = icon_of ? new QListWidgetItem(object_icon(*icon_of), text) : new QListWidgetItem(text);
        item->setToolTip(text);
        plan_->addItem(item);
    }
}

}  // namespace wq::gui
