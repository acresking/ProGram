// ProGram's own data on this computer: what the user chose, and the files
// published in the "perks-data" branch. Uses the same names and formats as
// ProGram for Android, so a phone's backup can be read here.
#pragma once

#include <QtCore/QJsonObject>

namespace Program {

// tdata/program_settings.json: "clubs" and "branches" are arrays of ids,
// "basket" maps a barcode to a quantity, "filter", "filter_words",
// "priorities" (channel id to 2 high, 0 low, -1 blocked).
[[nodiscard]] QJsonObject Settings();
[[nodiscard]] QJsonValue Setting(const QString &key);
void SetSetting(const QString &key, const QJsonValue &value);
void ReplaceSettings(const QJsonObject &values);
[[nodiscard]] rpl::producer<> SettingsChanges();

[[nodiscard]] QStringList StringsOf(const QJsonValue &value);
[[nodiscard]] QByteArray Gunzip(const QByteArray &data, int limit);
[[nodiscard]] QByteArray Gzip(const QByteArray &data);

// Gives the saved copy at once when there is one, then the fresh file when
// it differs. An empty result means that there is nothing to show.
// The callback is called on the main thread while the guard is alive.
void LoadPublished(
	not_null<QObject*> guard,
	const QString &path,
	Fn<void(QByteArray)> done);

// The word filter of music titles.
[[nodiscard]] QString DefaultFilterWords();
[[nodiscard]] QString FilterWords(const QString &text);

} // namespace Program
