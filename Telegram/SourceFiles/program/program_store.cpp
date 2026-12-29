#include "program/program_store.h"

#include "logs.h"
#include "settings.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QRegularExpression>
#include <QtCore/QSaveFile>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

#include <zlib.h>

namespace Program {
namespace {

constexpr auto kBase = "https://raw.githubusercontent.com/"
	"acresking/ProGram/perks-data/"_cs;
constexpr auto kMaxDownload = 32 * 1024 * 1024;
constexpr auto kMaxUnpacked = 256 * 1024 * 1024;

struct Data {
	QJsonObject values;
	rpl::event_stream<> changes;
	std::vector<QRegularExpression> filter;
	bool filterReady = false;
};

[[nodiscard]] QString Path() {
	return cWorkingDir() + u"tdata/program_settings.json"_q;
}

[[nodiscard]] QByteArray ReadAll(const QString &path) {
	auto file = QFile(path);
	return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

void WriteAll(const QString &path, const QByteArray &data) {
	auto file = QSaveFile(path);
	if (!file.open(QIODevice::WriteOnly)
		|| file.write(data) != data.size()
		|| !file.commit()) {
		LOG(("ProGram Error: could not write %1").arg(path));
	}
}

[[nodiscard]] Data &Instance() {
	static auto result = [] {
		auto data = std::make_unique<Data>();
		data->values = QJsonDocument::fromJson(ReadAll(Path())).object();
		return data;
	}();
	return *result;
}

void Changed() {
	auto &data = Instance();
	data.filterReady = false;
	WriteAll(
		Path(),
		QJsonDocument(data.values).toJson(QJsonDocument::Indented));
	data.changes.fire({});
}

[[nodiscard]] QString CachePath(const QString &path) {
	auto name = path;
	name.replace('/', '_');
	return cWorkingDir() + u"tdata/program_cache/"_q + name;
}

} // namespace

QJsonObject Settings() {
	return Instance().values;
}

QJsonValue Setting(const QString &key) {
	return Instance().values.value(key);
}

void SetSetting(const QString &key, const QJsonValue &value) {
	auto &data = Instance();
	if (data.values.value(key) != value) {
		data.values.insert(key, value);
		Changed();
	}
}

void ReplaceSettings(const QJsonObject &values) {
	auto &data = Instance();
	if (data.values != values) {
		data.values = values;
		Changed();
	}
}

rpl::producer<> SettingsChanges() {
	return Instance().changes.events();
}

QStringList StringsOf(const QJsonValue &value) {
	auto result = QStringList();
	const auto list = value.toArray();
	for (const auto &entry : list) {
		result.push_back(entry.toString());
	}
	return result;
}

QByteArray Gunzip(const QByteArray &data, int limit) {
	auto stream = z_stream{};
	if (inflateInit2(&stream, 16 + MAX_WBITS) != Z_OK) {
		return QByteArray();
	}
	const auto guard = gsl::finally([&] { inflateEnd(&stream); });
	stream.avail_in = uInt(data.size());
	stream.next_in = reinterpret_cast<Bytef*>(
		const_cast<char*>(data.constData()));

	auto result = QByteArray();
	auto chunk = QByteArray(256 * 1024, Qt::Uninitialized);
	while (true) {
		stream.avail_out = uInt(chunk.size());
		stream.next_out = reinterpret_cast<Bytef*>(chunk.data());
		const auto code = inflate(&stream, Z_NO_FLUSH);
		if (code != Z_OK && code != Z_STREAM_END) {
			return QByteArray();
		}
		result.append(
			chunk.constData(),
			int(chunk.size()) - int(stream.avail_out));
		if (result.size() > limit) {
			return QByteArray();
		} else if (code == Z_STREAM_END) {
			return result;
		} else if (!stream.avail_in && stream.avail_out) {
			return QByteArray();
		}
	}
}

QByteArray Gzip(const QByteArray &data) {
	auto stream = z_stream{};
	if (deflateInit2(
			&stream,
			Z_DEFAULT_COMPRESSION,
			Z_DEFLATED,
			16 + MAX_WBITS,
			8,
			Z_DEFAULT_STRATEGY) != Z_OK) {
		return QByteArray();
	}
	const auto guard = gsl::finally([&] { deflateEnd(&stream); });
	auto result = QByteArray(
		int(deflateBound(&stream, uLong(data.size()))) + 64,
		Qt::Uninitialized);
	stream.avail_in = uInt(data.size());
	stream.next_in = reinterpret_cast<Bytef*>(
		const_cast<char*>(data.constData()));
	stream.avail_out = uInt(result.size());
	stream.next_out = reinterpret_cast<Bytef*>(result.data());
	if (deflate(&stream, Z_FINISH) != Z_STREAM_END) {
		return QByteArray();
	}
	result.resize(int(result.size()) - int(stream.avail_out));
	return result;
}

void LoadPublished(
		not_null<QObject*> guard,
		const QString &path,
		Fn<void(QByteArray)> done) {
	const auto packed = path.endsWith(u".gz"_q);
	const auto cache = CachePath(path);
	const auto alive = QPointer<QObject>(guard.get());

	// Unpacking takes a moment for the big files, so not on the main thread.
	const auto give = [=](QByteArray data) {
		crl::async([=] {
			const auto result = packed ? Gunzip(data, kMaxUnpacked) : data;
			crl::on_main([=] {
				if (alive) {
					done(result);
				}
			});
		});
	};
	const auto saved = ReadAll(cache);
	if (!saved.isEmpty()) {
		give(saved);
	}

	const auto network = new QNetworkAccessManager(guard.get());
	auto request = QNetworkRequest(QUrl(kBase.utf16() + path));
	request.setTransferTimeout(60000);
	const auto reply = network->get(request);
	QObject::connect(reply, &QNetworkReply::finished, guard.get(), [=] {
		const auto data = (reply->error() == QNetworkReply::NoError)
			? reply->read(kMaxDownload)
			: QByteArray();
		network->deleteLater();
		if (data.isEmpty()) {
			if (saved.isEmpty()) {
				done(QByteArray());
			}
		} else if (data != saved) {
			QDir().mkpath(cWorkingDir() + u"tdata/program_cache"_q);
			WriteAll(cache, data);
			give(data);
		}
	});
}

QString DefaultFilterWords() {
	return u"זונה,שרמוטה,מניאק,בן זונה,כוסאמאשלך,הומו,מזדיין,זין,שרלילה,"
		"fuck,shit,bitch,asshole,cunt,dick,bastard,slut"_q;
}

QString FilterWords(const QString &text) {
	if (text.isEmpty()) {
		return text;
	}
	auto &data = Instance();
	if (!data.filterReady) {
		data.filterReady = true;
		data.filter.clear();
		if (data.values.value(u"filter"_q).toBool(true)) {
			const auto words = data.values.value(u"filter_words"_q).toString(
				DefaultFilterWords());
			for (const auto &part : words.split(',', Qt::SkipEmptyParts)) {
				const auto word = part.trimmed();
				if (!word.isEmpty()) {
					data.filter.emplace_back(
						u"(?<![\\p{L}\\p{N}])%1(?![\\p{L}\\p{N}])"_q.arg(
							QRegularExpression::escape(word)),
						QRegularExpression::CaseInsensitiveOption
						| QRegularExpression::UseUnicodePropertiesOption);
				}
			}
		}
	}
	auto result = text;
	for (const auto &expression : data.filter) {
		result.replace(expression, u"***"_q);
	}
	return result;
}

} // namespace Program
