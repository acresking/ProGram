#include "program/program_sync.h"

#include "base/timer.h"
#include "base/weak_ptr.h"
#include "data/data_channel.h"
#include "data/data_document.h"
#include "data/data_file_origin.h"
#include "data/data_media_types.h"
#include "data/data_session.h"
#include "history/history.h"
#include "history/history_item.h"
#include "logs.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "mtproto/sender.h"
#include "program/program_store.h"
#include "settings.h"

#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QMessageAuthenticationCode>

extern "C" {
#include <openssl/evp.h>
} // extern "C"

#ifndef PROGRAM_BACKUP_KEY
#define PROGRAM_BACKUP_KEY
#endif // PROGRAM_BACKUP_KEY

#define PROGRAM_TEXT_DETAIL(...) #__VA_ARGS__
#define PROGRAM_TEXT(...) PROGRAM_TEXT_DETAIL(__VA_ARGS__)

namespace Program {
namespace {

// The same names as in ProgramBackup.java and ProgramBackupCodec.java.
constexpr auto kGroupTitle = "program Backup Notes"_cs;
constexpr auto kFileName = "ProGram-Backup.program"_cs;
constexpr auto kKey = PROGRAM_TEXT(PROGRAM_BACKUP_KEY);
constexpr auto kHeader = 18;
constexpr auto kTag = 16;
constexpr auto kVersion = 2;
constexpr auto kMaxFile = 16 * 1024 * 1024;

constexpr auto kFirstSync = crl::time(30) * 1000;
constexpr auto kSyncEach = crl::time(3600) * 1000;
constexpr auto kPollEach = crl::time(500);

[[nodiscard]] QByteArray Decode(const QByteArray &data, uint64 userId) {
	const auto size = int(data.size()) - kHeader - kTag;
	if (size <= 0
		|| data.size() > kMaxFile
		|| !data.startsWith("PGBK")
		|| data[4] != char(kVersion)) {
		return QByteArray();
	}
	const auto scope = (data[5] == char(1))
		? (QByteArray("account:") + QByteArray::number(quint64(userId)))
		: QByteArray("device");
	const auto key = QMessageAuthenticationCode::hash(
		QByteArray("ProGram backup v2|") + scope,
		QByteArray(kKey),
		QCryptographicHash::Sha256);
	const auto bytes = reinterpret_cast<const uchar*>(data.constData());
	const auto tag = data.right(kTag);

	auto result = QByteArray(size, Qt::Uninitialized);
	auto length = 0;
	auto last = 0;
	const auto context = EVP_CIPHER_CTX_new();
	const auto good = context
		&& (EVP_DecryptInit_ex(
			context,
			EVP_aes_256_gcm(),
			nullptr,
			reinterpret_cast<const uchar*>(key.constData()),
			bytes + 6) == 1)
		&& (EVP_DecryptUpdate(
			context,
			nullptr,
			&length,
			bytes,
			kHeader) == 1)
		&& (EVP_DecryptUpdate(
			context,
			reinterpret_cast<uchar*>(result.data()),
			&length,
			bytes + kHeader,
			size) == 1)
		&& (EVP_CIPHER_CTX_ctrl(
			context,
			EVP_CTRL_GCM_SET_TAG,
			kTag,
			const_cast<char*>(tag.constData())) == 1)
		&& (EVP_DecryptFinal_ex(
			context,
			reinterpret_cast<uchar*>(result.data()) + length,
			&last) == 1);
	EVP_CIPHER_CTX_free(context);
	return good ? Gunzip(result, kMaxFile) : QByteArray();
}

// Entries look like { "type": "string", "value": "..." }.
[[nodiscard]] QJsonValue Stored(
		const QJsonObject &preferences,
		const QString &key) {
	return preferences.value(key).toObject().value(u"value"_q);
}

[[nodiscard]] QJsonDocument StoredJson(
		const QJsonObject &preferences,
		const QString &key) {
	return QJsonDocument::fromJson(
		Stored(preferences, key).toString().toUtf8());
}

void Apply(const QJsonObject &data) {
	auto values = Settings();
	const auto set = [&](const QString &key, const QJsonValue &value) {
		if (!value.isUndefined() && !value.isNull()) {
			values.insert(key, value);
		}
	};
	if (const auto i = data.find(u"program_perks_channels"_q)
		; i != data.end()) {
		const auto perks = i->toObject();
		set(u"clubs"_q, Stored(perks, u"wallet"_q));
		for (const auto &key : { u"basket"_q, u"fav"_q }) {
			if (const auto json = StoredJson(perks, key); json.isObject()) {
				set(key, json.object());
			}
		}
		if (const auto json = StoredJson(perks, u"branches"_q)
			; json.isArray()) {
			set(u"branches"_q, json.array());
		}
	}
	if (const auto i = data.find(u"program_profanity_filter"_q)
		; i != data.end()) {
		const auto filter = i->toObject();
		set(u"filter"_q, Stored(filter, u"enabled"_q));
		set(u"filter_words"_q, Stored(filter, u"words"_q));
	}
	if (const auto i = data.find(u"program_channel_priorities"_q)
		; i != data.end()) {
		const auto stored = i->toObject();
		auto priorities = QJsonObject();
		for (auto j = stored.begin(); j != stored.end(); ++j) {
			if (j.key().startsWith(u"priority_"_q)) {
				const auto id = j.key().mid(9);
				if (!priorities.contains(id)) {
					priorities.insert(
						id,
						Stored(stored, j.key()).toInt(1));
				}
			} else if (j.key().startsWith(u"blocked_"_q)
				&& Stored(stored, j.key()).toBool()) {
				priorities.insert(j.key().mid(8), -1);
			}
		}
		set(u"priorities"_q, priorities);
	}
	ReplaceSettings(values);
}

class Sync final : public base::has_weak_ptr {
public:
	Sync(not_null<Main::Domain*> domain);

	void start();
	[[nodiscard]] QString text() const {
		return _text;
	}
	[[nodiscard]] rpl::producer<> changes() const {
		return _changes.events();
	}

private:
	void setSession(Main::Session *session);
	void findGroup();
	void search(not_null<ChannelData*> channel);
	void poll();
	void downloaded();
	void finish(const QString &text);

	base::weak_ptr<Main::Session> _session;
	std::unique_ptr<MTP::Sender> _api;
	DocumentData *_document = nullptr;
	QString _path;
	QString _text;
	bool _working = false;
	base::Timer _startTimer;
	base::Timer _pollTimer;
	rpl::event_stream<> _changes;
	rpl::lifetime _lifetime;

};

base::weak_ptr<Sync> Instance;

Sync::Sync(not_null<Main::Domain*> domain)
: _path(cWorkingDir() + u"tdata/program_cache/phone.program"_q)
, _startTimer([=] { start(); })
, _pollTimer([=] { poll(); }) {
	domain->activeSessionChanges(
	) | rpl::on_next([=](Main::Session *session) {
		setSession(session);
	}, _lifetime);
}

void Sync::setSession(Main::Session *session) {
	if (_session.get() == session) {
		return;
	}
	_pollTimer.cancel();
	_document = nullptr;
	_working = false;
	_api = nullptr;
	_session = base::make_weak(session);
	if (session) {
		_api = std::make_unique<MTP::Sender>(&session->mtp());
		_startTimer.callOnce(kFirstSync);
	} else {
		_startTimer.cancel();
	}
}

void Sync::start() {
	if (!_session || _working || !SyncAvailable()) {
		return;
	}
	_working = true;
	_text = u"מסנכרן…"_q;
	_changes.fire({});
	_startTimer.callOnce(kSyncEach);
	findGroup();
}

void Sync::findGroup() {
	const auto owner = &_session->data();
	const auto lookup = [=] {
		auto result = (ChannelData*)nullptr;
		owner->enumerateGroups([&](not_null<PeerData*> peer) {
			const auto channel = peer->asChannel();
			if (channel
				&& channel->amCreator()
				&& channel->name() == kGroupTitle.utf16()) {
				result = channel;
			}
		});
		return result;
	};
	if (const auto channel = lookup()) {
		search(channel);
		return;
	}
	// The group may be in the archive, which is not loaded yet.
	_api->request(MTPcontacts_Search(
		MTP_flags(0),
		MTP_string(kGroupTitle.utf16()),
		MTP_int(20)
	)).done([=](const MTPcontacts_Found &result) {
		const auto &data = result.data();
		owner->processUsers(data.vusers());
		owner->processChats(data.vchats());
		if (const auto channel = lookup()) {
			search(channel);
		} else {
			finish(u"לא נמצא גיבוי של הטלפון בחשבון הזה"_q);
		}
	}).fail([=] {
		finish(u"הסנכרון נכשל"_q);
	}).send();
}

void Sync::search(not_null<ChannelData*> channel) {
	_api->request(MTPmessages_Search(
		MTP_flags(0),
		channel->input(),
		MTP_string(), // q
		MTP_inputPeerEmpty(),
		MTPInputPeer(), // saved_peer_id
		MTPVector<MTPReaction>(), // saved_reaction
		MTPint(), // top_msg_id
		MTP_inputMessagesFilterDocument(),
		MTP_int(0), // min_date
		MTP_int(0), // max_date
		MTP_int(0), // offset_id
		MTP_int(0), // add_offset
		MTP_int(20),
		MTP_int(0), // max_id
		MTP_int(0), // min_id
		MTP_long(0) // hash
	)).done([=](const MTPmessages_Messages &result) {
		const auto owner = &_session->data();
		auto newest = (HistoryItem*)nullptr;
		result.match([](const MTPDmessages_messagesNotModified &) {
		}, [&](const auto &data) {
			owner->processUsers(data.vusers());
			owner->processChats(data.vchats());
			for (const auto &message : data.vmessages().v) {
				const auto item = owner->addNewMessage(
					message,
					MessageFlags(),
					NewMessageType::Existing);
				const auto media = item ? item->media() : nullptr;
				const auto document = media ? media->document() : nullptr;
				if (document
					&& document->filename() == kFileName.utf16()
					&& (!newest || item->id > newest->id)) {
					newest = item;
				}
			}
		});
		if (!newest) {
			finish(u"אין עדיין גיבוי חדש מהטלפון"_q);
			return;
		}
		_document = newest->media()->document();
		if (_document->size > kMaxFile) {
			finish(u"הגיבוי גדול מדי"_q);
			return;
		}
		QDir().mkpath(QFileInfo(_path).absolutePath());
		QFile::remove(_path);
		_document->save(Data::FileOrigin(newest->fullId()), _path);
		_pollTimer.callEach(kPollEach);
	}).fail([=] {
		finish(u"הסנכרון נכשל"_q);
	}).send();
}

void Sync::poll() {
	if (!_document) {
		_pollTimer.cancel();
	} else if (!_document->loading()) {
		_pollTimer.cancel();
		downloaded();
	}
}

void Sync::downloaded() {
	auto file = QFile(_path);
	const auto data = file.open(QIODevice::ReadOnly)
		? file.readAll()
		: QByteArray();
	file.close();
	QFile::remove(_path);
	const auto error = data.isEmpty()
		? u"ההורדה נכשלה"_q
		: ImportFile(data, _session->userId().bare);
	finish(error.isEmpty()
		? u"סונכרן "_q + QDateTime::currentDateTime().toString(
			u"dd.MM HH:mm"_q)
		: error);
}

void Sync::finish(const QString &text) {
	_pollTimer.cancel();
	_document = nullptr;
	_working = false;
	_text = text;
	_changes.fire({});
}

} // namespace

bool SyncAvailable() {
	return QByteArray(kKey).size() == 64;
}

void StartSync(not_null<Main::Domain*> domain, rpl::lifetime &lifetime) {
	Instance = base::make_weak(lifetime.make_state<Sync>(domain));
}

void SyncNow() {
	if (const auto sync = Instance.get()) {
		SetSetting(u"synced"_q, QJsonValue());
		sync->start();
	}
}

QString SyncText() {
	const auto sync = Instance.get();
	return sync ? sync->text() : QString();
}

rpl::producer<> SyncChanges() {
	if (const auto sync = Instance.get()) {
		return sync->changes();
	}
	return rpl::never<>();
}

QString ImportFile(const QByteArray &data, uint64 userId) {
	if (!SyncAvailable()) {
		return u"הבנייה הזאת לא תומכת בקובצי ProGram"_q;
	}
	const auto json = Decode(data, userId);
	if (json.isEmpty()) {
		return u"הקובץ פגום או שייך לחשבון אחר"_q;
	}
	const auto root = QJsonDocument::fromJson(json).object();
	const auto client = root.value(u"client"_q).toString();
	if (client == u"program-settings"_q) {
		Apply(root.value(u"program"_q).toObject());
		return QString();
	} else if (client != u"program"_q) {
		return u"זה לא קובץ של ProGram"_q;
	}
	// What was changed here after the last backup stays.
	const auto made = root.value(u"createdAt"_q).toDouble();
	if (made <= Setting(u"synced"_q).toDouble()) {
		return QString();
	}
	Apply(root.value(u"data"_q).toObject());
	SetSetting(u"synced"_q, made);
	return QString();
}

} // namespace Program
