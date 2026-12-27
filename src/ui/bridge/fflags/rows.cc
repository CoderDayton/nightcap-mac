// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <set>
#include <utility>

#include "bridge/fflags/controller.h"
#include "bridge/value_convert.h"

namespace nightcap::ui {
namespace {

using settings::CatalogFlag;
using settings::FlagRow;
using settings::Preset;
using settings::PresetFlag;

constexpr int kNotSent = -1;
constexpr int kCustomLevel = -2;

std::vector<PresetFlag> Held(const Preset* preset, std::span<const std::string_view> names) {
    std::vector<PresetFlag> held;
    if (preset == nullptr) return held;
    for (const PresetFlag& flag : preset->flags) {
        if (std::ranges::find(names, flag.name) != names.end()) held.push_back(flag);
    }
    return held;
}

QString GroupName(settings::FlagGroup group) {
    for (const settings::FlagGroupInfo& info : settings::FlagGroups()) {
        if (info.id == group) return ToQString(info.name);
    }
    return QString();
}

QVariantMap Option(int level, const QString& label) {
    return {{QStringLiteral("value"), QString::number(level)}, {QStringLiteral("label"), label}};
}

QString Subtitle(const CatalogFlag& flag) { return ToQString(flag.details.empty() ? flag.summary : flag.details); }

QString Title(const CatalogFlag& flag) {
    const QString name = ToQString(flag.name());
    if (flag.names.size() == 1) return name;
    return FFlagsController::tr("%1 +%n more", nullptr, static_cast<int>(flag.names.size() - 1)).arg(name);
}

QVariantList CatalogRecord(const CatalogFlag& flag, const FlagRow* row, bool changed) {
    QVariantList levels;
    if (flag.levels.size() > 1) {
        for (std::size_t index = 0; index < flag.levels.size(); ++index) {
            levels.append(Option(static_cast<int>(index), ToQString(flag.levels[index].label)));
        }
        // Nightcap sends these itself when they are unset, so unset is its choice, not Roblox's.
        const bool ours = flag.name() == "FIntDebugForceMSAASamples" || flag.name() == "DFFlagDisableDPIScale";
        levels.append(
            Option(kNotSent, ours ? FFlagsController::tr("Nightcap default") : FFlagsController::tr("Roblox default")));
    }
    const bool on = row != nullptr && row->on;
    int level = kNotSent;
    if (on) level = row->level ? static_cast<int>(*row->level) : kCustomLevel;
    const settings::FlagNumber number = flag.number.value_or(settings::FlagNumber{});
    const auto* held = row == nullptr ? nullptr : std::get_if<std::int64_t>(&row->value);
    const qint64 shown = held != nullptr ? *held : number.fallback;
    const QString kind = !flag.levels.empty() ? (levels.isEmpty() ? QStringLiteral("toggle") : QStringLiteral("levels"))
                                              : QStringLiteral("number");
    return {
        ToQString(flag.name()),
        GroupName(flag.group),
        kind,
        Title(flag),
        Subtitle(flag),
        levels,
        level,
        on,
        shown,
        std::min<qint64>(number.minimum, shown),
        std::max<qint64>(number.maximum, shown),
        static_cast<qint64>(number.step),
        QString(),
        changed,
        row != nullptr};
}

QVariantList UserRecord(const FlagRow& row, const QString& section, bool changed) {
    const QString kind = row.removed ? QStringLiteral("removed") : QStringLiteral("custom");
    const QString subtitle =
        row.removed ? FFlagsController::tr("Roblox no longer has this flag, so it does nothing.") : QString();
    return {
        ToQString(row.name),
        section,
        kind,
        ToQString(row.name),
        subtitle,
        QVariantList(),
        kNotSent,
        row.on,
        0,
        0,
        0,
        1,
        ToQString(settings::FlagValueJson(row.value)),
        changed,
        true};
}

}

QString FFlagsController::ownSection() const { return tr("Your flags"); }

bool FFlagsController::narrowed() const { return !query_.trimmed().isEmpty() || filter_ != QLatin1String("all"); }

void FFlagsController::Rebuild() {
    QList<QVariantList> records;
    const Preset* staged = editor_ ? editor_->staged().Find(editor_->staged().active) : nullptr;
    bool own = false;
    const auto finish = [&] {
        flags_.Sync(std::move(records), "key");
        if (std::exchange(own_shown_, own) != own) emit ownShownChanged();
    };
    if (staged == nullptr) return finish();
    const Preset* saved = editor_->saved().Find(staged->name);
    const std::vector<FlagRow> rows = settings::PresetRows(*staged);
    std::set<std::string> wanted;
    const bool searching = !query_.trimmed().isEmpty();
    if (searching) {
        for (const settings::SearchHit& hit :
             settings::SearchFlags(query_.trimmed().toStdString(), std::nullopt, staged)) {
            wanted.insert(hit.name);
        }
    }
    const auto keep = [&](const std::string& name, bool on, bool changed) {
        if (searching && !wanted.contains(name)) return false;
        if (filter_ == QLatin1String("on")) return on;
        if (filter_ == QLatin1String("changed")) return changed;
        return true;
    };
    for (const FlagRow& row : rows) {
        if (row.catalog != nullptr) continue;
        const std::string_view names[] = {row.name};
        const bool changed = Held(staged, names) != Held(saved, names);
        if (!keep(row.name, row.on, changed)) continue;
        records.append(UserRecord(row, ownSection(), changed));
        own = true;
    }
    for (const settings::FlagGroupInfo& group : settings::FlagGroups()) {
        for (const CatalogFlag& flag : settings::FlagCatalogue()) {
            if (flag.group != group.id) continue;
            const auto row = std::ranges::find(rows, &flag, &FlagRow::catalog);
            const bool changed = Held(staged, flag.names) != Held(saved, flag.names);
            const bool on = row != rows.end() && row->on;
            if (keep(std::string(flag.name()), on, changed)) {
                records.append(CatalogRecord(flag, row == rows.end() ? nullptr : &*row, changed));
            }
        }
    }
    finish();
}

bool FFlagsController::Present(const std::string& key) const {
    const std::vector<FlagRow> rows = editor_->Rows(editor_->staged().active);
    return std::ranges::any_of(rows, [&](const FlagRow& row) {
        return row.name == key || std::ranges::find(row.names, key) != row.names.end();
    });
}

bool FFlagsController::setOn(const QString& key, bool on) {
    if (busy_ || !editor_) return false;
    const std::string name = key.toStdString();
    const std::string preset = editor_->staged().active;
    if (!Present(name)) return on ? Done(editor_->AddCatalogFlag(preset, name)) : true;
    return Done(editor_->SetOn(preset, name, on));
}

bool FFlagsController::setLevel(const QString& key, int level) {
    if (busy_ || !editor_) return false;
    if (level < 0) return setOn(key, false);
    const std::string name = key.toStdString();
    const std::string preset = editor_->staged().active;
    if (!Present(name)) {
        const settings::PresetResult added = editor_->AddCatalogFlag(preset, name);
        if (!added) return Done(added);
    }
    const settings::PresetResult set = editor_->SetLevel(preset, name, static_cast<std::size_t>(level));
    return Done(set ? editor_->SetOn(preset, name, true) : set);
}

bool FFlagsController::setNumber(const QString& key, qint64 number) {
    if (busy_ || !editor_) return false;
    const std::string name = key.toStdString();
    const std::string preset = editor_->staged().active;
    if (!Present(name)) {
        const settings::PresetResult added = editor_->AddCatalogFlag(preset, name);
        if (!added) return Done(added);
    }
    return Done(editor_->SetNumber(preset, name, number));
}

bool FFlagsController::setValue(const QString& key, const QString& json) {
    if (busy_ || !editor_) return false;
    const std::optional<settings::FlagValue> value = settings::ParseFlagValue(json.trimmed().toStdString());
    if (!value) return Done(std::unexpected(settings::PresetError::kBadValue));
    return Done(editor_->SetFlag(editor_->staged().active, key.trimmed().toStdString(), *value));
}

bool FFlagsController::removeFlag(const QString& key) {
    if (busy_ || !editor_) return false;
    return Done(editor_->RemoveRow(editor_->staged().active, key.toStdString()));
}

}
