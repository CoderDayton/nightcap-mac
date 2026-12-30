// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/setting_item.h"

#include <QFileInfo>
#include <QVariantMap>

#include <algorithm>
#include <ranges>

#include "bridge/config_controller.h"
#include "bridge/value_convert.h"
#include "nightcap/config/bindable_keys.h"

namespace nightcap::ui {
namespace {

using settings::Control;
using settings::Setting;
using settings::Value;

constexpr std::size_t kSegmentedChoices = 5;
constexpr std::size_t kSegmentedLetters = 60;

SettingItem::Kind KindOf(const Setting& setting) {
    switch (setting.control) {
    case Control::kToggle: return SettingItem::Toggle;
    case Control::kChoice: {
        std::size_t letters = 0;
        for (const settings::Choice& choice : setting.choices) letters += choice.label.size();
        const bool fits = setting.choices.size() <= kSegmentedChoices && letters <= kSegmentedLetters;
        return fits ? SettingItem::Segmented : SettingItem::Combo;
    }
    case Control::kFrameRate: return SettingItem::FrameRate;
    case Control::kNumber: return SettingItem::Number;
    case Control::kSlider: return setting.choices.empty() ? SettingItem::Slider : SettingItem::PresetSlider;
    case Control::kText: return SettingItem::Text;
    case Control::kSecret: return SettingItem::Secret;
    case Control::kFile: return SettingItem::File;
    case Control::kPicture: return SettingItem::Picture;
    case Control::kChoiceOrFile: return SettingItem::ChoiceOrFile;
    case Control::kDevice: return SettingItem::Device;
    case Control::kHostPort: return SettingItem::HostPort;
    case Control::kAction: return SettingItem::Action;
    case Control::kKey: return SettingItem::KeyBind;
    }
    return SettingItem::Action;
}

QVariantMap ChoiceEntry(const QString& value, const QString& label) {
    return {{QStringLiteral("value"), value}, {QStringLiteral("label"), label}};
}

bool ChoiceLike(SettingItem::Kind kind) {
    return kind == SettingItem::Segmented || kind == SettingItem::Combo || kind == SettingItem::Device ||
           kind == SettingItem::ChoiceOrFile;
}

}

SettingItem::SettingItem(const Setting& setting, ConfigController* controller)
    : QObject(controller), setting_(setting), controller_(controller), kind_(KindOf(setting)) {}

QString SettingItem::key() const { return ToQString(setting_.key); }
QString SettingItem::label() const { return ToQString(setting_.label); }
QString SettingItem::help() const { return ToQString(setting_.help); }
QString SettingItem::tip() const { return ToQString(setting_.tip); }

bool SettingItem::switchable() const {
    if (kind_ == Toggle) return true;
    const auto values = setting_.choices | std::views::transform(&settings::Choice::value);
    return setting_.control == Control::kChoice && setting_.choices.size() == 2 &&
           std::ranges::contains(values, "on") && std::ranges::contains(values, "off");
}
QString SettingItem::inactiveReason() const { return ToQString(setting_.inactive_reason); }
QString SettingItem::fileFilter() const { return ToQString(setting_.file_filter); }

bool SettingItem::present() const {
    if (kind_ != File && kind_ != Picture) return false;
    const QString path = value().toString();
    return !path.isEmpty() && QFileInfo(path).isFile();
}

QVariantList SettingItem::choices() const {
    if (kind_ == Device && !device_choices_.isEmpty()) return device_choices_;
    QVariantList list;
    const settings::ConfigEditor* editor = controller_->editor();
    const bool required = editor != nullptr && editor->IsRequired(setting_.key);
    for (const settings::Choice& choice : setting_.choices) {
        if (required && choice.value == "0") continue;  // it cannot be off now
        const QString value = ToQString(choice.value);
        const QString note = choice_notes_.value(value).toString();
        const QString label = ToQString(choice.label);
        QVariantMap entry = ChoiceEntry(value, note.isEmpty() ? label : QStringLiteral("%1 (%2)").arg(label, note));
        const QString blocked = choice_blocks_.value(value).toString();
        const QString notice = choice_notices_.value(value).toString();
        if (!blocked.isEmpty()) entry.insert(QStringLiteral("blocked"), blocked);
        if (!notice.isEmpty()) entry.insert(QStringLiteral("notice"), notice);
        list.append(entry);
    }
    const QString current = choice();
    const std::string raw = current.toStdString();
    const bool known = std::ranges::find(setting_.choices, raw, &settings::Choice::value) != setting_.choices.end();
    if (ChoiceLike(kind_) && !known) list.append(ChoiceEntry(current, current));
    return list;
}

QVariant SettingItem::value() const {
    const settings::ConfigEditor* editor = controller_->editor();
    return editor == nullptr ? QVariant() : ToVariant(setting_, editor->Get(setting_.key));
}

QString SettingItem::choice() const {
    const settings::ConfigEditor* editor = controller_->editor();
    if (editor == nullptr) return QString();
    const Value current = editor->Get(setting_.key);
    if (const auto* rate = std::get_if<settings::FrameRate>(&current)) return FrameRateChoice(*rate);
    if (kind_ == PresetSlider) {
        const auto* number = std::get_if<std::int64_t>(&current);
        const std::string shown = number != nullptr && !custom_pending_ ? std::to_string(*number) : std::string();
        const bool preset =
            std::ranges::find(setting_.choices, shown, &settings::Choice::value) != setting_.choices.end();
        return ToQString(preset ? std::string_view(shown) : settings::kCustomChoice);
    }
    const auto* text = std::get_if<std::string>(&current);
    if (kind_ == ChoiceOrFile) {
        // Anything that isn't a listed name is a file.
        const auto named = settings::CanonicalChoice(setting_, text != nullptr ? *text : std::string());
        if (custom_pending_ || !named || *named == settings::kCustomChoice) return ToQString(settings::kCustomChoice);
        return ToQString(*named);
    }
    if (text == nullptr) return QString();
    const auto canonical = settings::CanonicalChoice(setting_, *text);
    return canonical ? ToQString(*canonical) : ToQString(*text);
}

qint64 SettingItem::number() const {
    const settings::ConfigEditor* editor = controller_->editor();
    if (editor == nullptr) return 0;
    const Value current = editor->Get(setting_.key);
    if (const auto* number = std::get_if<std::int64_t>(&current)) return *number;
    if (const auto* rate = std::get_if<settings::FrameRate>(&current)) {
        return rate->mode == settings::FrameRate::Mode::kFixed ? rate->fixed_fps : custom_rate_;
    }
    return 0;
}

QString SettingItem::keyLabel() const {
    const settings::ConfigEditor* editor = controller_->editor();
    return editor == nullptr ? QString() : DisplayText(setting_, editor->Get(setting_.key));
}

bool SettingItem::changed() const {
    const settings::ConfigEditor* editor = controller_->editor();
    return editor != nullptr && editor->IsChanged(setting_.key);
}

bool SettingItem::active() const {
    const settings::ConfigEditor* editor = controller_->editor();
    return editor != nullptr && editor->IsActive(setting_.key);
}

QString SettingItem::conflict() const {
    const settings::ConfigEditor* editor = controller_->editor();
    if (editor == nullptr) return QString();
    return ToQString(editor->Conflict(setting_.key).value_or(std::string()));
}

void SettingItem::SetDeviceChoices(QVariantList choices) {
    device_choices_ = std::move(choices);
    emit choicesChanged();
}

void SettingItem::SetChoiceNotes(QVariantMap notes) {
    if (notes == choice_notes_) return;
    choice_notes_ = std::move(notes);
    emit choicesChanged();
}

void SettingItem::SetChoiceState(const QString& value, const QString& blocked, const QString& notice) {
    if (choice_blocks_.value(value).toString() == blocked && choice_notices_.value(value).toString() == notice) return;
    choice_blocks_.insert(value, blocked);
    choice_notices_.insert(value, notice);
    emit choicesChanged();
}

void SettingItem::SetError(const QString& error) {
    if (error_ == error) return;
    error_ = error;
    emit errorChanged();
}

void SettingItem::NotifyValue() {
    emit valueChanged();
    if (ChoiceLike(kind_) || !setting_.required_when_any.empty()) emit choicesChanged();
}

void SettingItem::NotifyState() { emit stateChanged(); }

bool SettingItem::set(const QVariant& value) {
    custom_pending_ = false;
    return controller_->Set(*this, FromVariant(setting_, value));
}

bool SettingItem::choose(const QString& choice) {
    if (choice == this->choice()) return true;
    if (!choice_blocks_.value(choice).toString().isEmpty()) return false;
    if (kind_ == ChoiceOrFile) {
        custom_pending_ = choice == ToQString(settings::kCustomChoice);
        const bool done = custom_pending_ || controller_->Set(*this, ToStdString(choice));
        NotifyValue();
        return done;
    }
    if (kind_ == FrameRate) {
        custom_rate_ = number();
        return controller_->Set(*this, MakeFrameRate(choice, custom_rate_));
    }
    if (kind_ == PresetSlider) {
        custom_pending_ = choice == ToQString(settings::kCustomChoice);
        bool parsed = false;
        const qint64 preset = choice.toLongLong(&parsed);
        const bool done = custom_pending_ || (parsed && setNumber(preset));
        NotifyValue();
        return done;
    }
    return controller_->Set(*this, ToStdString(choice));
}

bool SettingItem::setNumber(qint64 number) {
    const std::int64_t clamped = settings::NumberValue(setting_, static_cast<double>(number));
    if (kind_ != FrameRate) return controller_->Set(*this, clamped);
    custom_rate_ = clamped;
    return controller_->Set(*this, MakeFrameRate(ToQString(kCustomFrameRate), clamped));
}

bool SettingItem::recordKey(quint32 native_scan_code) {
    // Wayland and X11 both number keys 8 above Linux.
    const config::BindableKey* key = config::FindKeyByLinuxKey(static_cast<int>(native_scan_code) - 8);
    return key != nullptr && controller_->Set(*this, std::string(key->name));
}

bool SettingItem::recordButton(int button) {
    const int number = button == Qt::MiddleButton    ? 2
                       : button == Qt::BackButton    ? 4
                       : button == Qt::ForwardButton ? 5
                                                     : 0;
    const config::BindableKey* key = config::FindKeyByCode(config::kMouseKeys + number);
    return key != nullptr && controller_->Set(*this, std::string(key->name));
}

void SettingItem::reset() {
    custom_pending_ = false;
    controller_->Reset(*this);
}

void SettingItem::trigger() { controller_->Trigger(key()); }

void SettingItem::dismissError() { SetError(QString()); }

QString SettingItem::check(const QVariant& value) const {
    const settings::ConfigEditor* editor = controller_->editor();
    if (editor == nullptr) return QString();
    return ToQString(editor->Check(setting_.key, FromVariant(setting_, value)).value_or(std::string()));
}

}
