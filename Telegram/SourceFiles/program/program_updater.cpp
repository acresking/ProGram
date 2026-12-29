#include "program/program_updater.h"

#include "program/program_version.h"
#include "base/timer.h"
#include "base/weak_ptr.h"
#include "core/application.h"
#include "data/data_channel.h"
#include "data/data_document.h"
#include "data/data_file_origin.h"
#include "data/data_media_types.h"
#include "data/data_peer_id.h"
#include "data/data_session.h"
#include "history/history.h"
#include "history/history_item.h"
#include "logs.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "mtproto/sender.h"
#include "settings.h"
#include "ui/boxes/confirm_box.h"
#include "window/window_controller.h"

#include <QtCore/QCryptographicHash>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QRegularExpression>
#include <QtCore/QVersionNumber>

extern "C" {
#include <openssl/evp.h>
} // extern "C"

namespace Program {
namespace {

// The channel is found by name but accepted only with its own id, so a
// name that moves to somebody else can't deliver files.
constexpr auto kChannelName = "FilesProGram"_cs;
constexpr auto kChannelId = uint64(4495951629);

constexpr auto kCheckEach = crl::time(3600) * 1000;
constexpr auto kFirstCheck = crl::time(20) * 1000;
constexpr auto kRetryAfterFail = crl::time(300) * 1000;
constexpr auto kProgressEach = crl::time(1000);
constexpr auto kSearchLimit = 50;

#ifdef Q_OS_WIN
constexpr auto kSystem = "Windows"_cs;
constexpr auto kExtension = "exe"_cs;
#else // Q_OS_WIN
constexpr auto kSystem = "Linux"_cs;
constexpr auto kExtension = "bin"_cs;
#endif // !Q_OS_WIN

// Written by tools/release_desktop.sh after the program itself:
// Ed25519 signature, version (padded with zeros), magic.
constexpr auto kMagic = "PGUPDT01"_cs;
constexpr auto kSignatureSize = 64;
constexpr auto kVersionSize = 16;
constexpr auto kTrailerSize = kSignatureSize + kVersionSize + 8;
constexpr uchar kPublicKey[32] = {
	0x1c, 0xb1, 0xad, 0x3a, 0x5a, 0x41, 0x5e, 0x33,
	0x0c, 0x8b, 0x73, 0x35, 0x39, 0x7f, 0xd7, 0xb3,
	0x6e, 0xfe, 0xe8, 0x03, 0x94, 0xab, 0xb8, 0xe8,
	0x42, 0x4e, 0x8e, 0x0b, 0x77, 0x80, 0x1c, 0x70,
};

[[nodiscard]] QString ExecutablePath() {
	return cExeDir() + cExeName();
}

[[nodiscard]] QString VersionFromName(const QString &name) {
	static const auto expression = QRegularExpression(
		u"^ProGram-%1-(\\d+\\.\\d+\\.\\d+)(?: ?\\(\\d+\\))?\\.%2$"_q.arg(
			kSystem.utf16(),
			kExtension.utf16()),
		QRegularExpression::CaseInsensitiveOption);
	const auto match = expression.match(name);
	return match.hasMatch() ? match.captured(1) : QString();
}

[[nodiscard]] bool Newer(const QString &version, const QString &than) {
	return QVersionNumber::fromString(version)
		> QVersionNumber::fromString(than);
}

[[nodiscard]] bool SignatureValid(
		const QByteArray &message,
		const QByteArray &signature) {
	const auto key = EVP_PKEY_new_raw_public_key(
		EVP_PKEY_ED25519,
		nullptr,
		kPublicKey,
		sizeof(kPublicKey));
	const auto context = EVP_MD_CTX_new();
	const auto result = key
		&& context
		&& (EVP_DigestVerifyInit(
			context,
			nullptr,
			nullptr,
			nullptr,
			key) == 1)
		&& (EVP_DigestVerify(
			context,
			reinterpret_cast<const uchar*>(signature.constData()),
			size_t(signature.size()),
			reinterpret_cast<const uchar*>(message.constData()),
			size_t(message.size())) == 1);
	EVP_MD_CTX_free(context);
	EVP_PKEY_free(key);
	return result;
}

// Copies the program out of the downloaded file while hashing it, and
// keeps the copy only when the signature fits this system and version.
[[nodiscard]] bool Unpack(
		const QString &from,
		const QString &to,
		const QString &version) {
	auto source = QFile(from);
	if (!source.open(QIODevice::ReadOnly)
		|| source.size() <= kTrailerSize) {
		return false;
	}
	const auto payload = source.size() - kTrailerSize;
	if (!source.seek(payload)) {
		return false;
	}
	const auto trailer = source.read(kTrailerSize);
	if (trailer.size() != kTrailerSize
		|| trailer.right(8) != QByteArray(kMagic.utf8())
		|| !source.seek(0)) {
		return false;
	}
	auto signedVersion = trailer.mid(kSignatureSize, kVersionSize);
	while (signedVersion.endsWith('\0')) {
		signedVersion.chop(1);
	}
	if (signedVersion != version.toUtf8()) {
		return false;
	}

	QFile::remove(to);
	auto target = QFile(to);
	if (!target.open(QIODevice::WriteOnly)) {
		return false;
	}
	auto hash = QCryptographicHash(QCryptographicHash::Sha256);
	for (auto left = payload; left > 0;) {
		const auto part = source.read(std::min(left, qint64(1024 * 1024)));
		if (part.isEmpty() || target.write(part) != part.size()) {
			target.close();
			QFile::remove(to);
			return false;
		}
		hash.addData(part);
		left -= part.size();
	}
	const auto flushed = target.flush();
	target.close();

	const auto message = QByteArray("ProGram update|")
		+ kSystem.utf8()
		+ '|'
		+ signedVersion
		+ '|'
		+ hash.result().toHex();
	if (!flushed
		|| !SignatureValid(message, trailer.left(kSignatureSize))) {
		QFile::remove(to);
		return false;
	}
#ifndef Q_OS_WIN
	QFile::setPermissions(to, QFile::permissions(ExecutablePath()));
#endif // !Q_OS_WIN
	return true;
}

class Updater final : public base::has_weak_ptr {
public:
	Updater(not_null<Main::Domain*> domain);

	[[nodiscard]] rpl::producer<UpdateStatus> statusValue() const {
		return _status.value();
	}
	[[nodiscard]] UpdateStatus status() const {
		return _status.current();
	}

	void check();
	void install();

private:
	void setSession(Main::Session *session);
	void resolve();
	void search(not_null<ChannelData*> channel);
	void found(const MTPmessages_Messages &result);
	void download(
		not_null<DocumentData*> document,
		FullMsgId origin,
		const QString &version);
	void progress();
	void downloaded();
	void fail(const QString &reason);

	base::weak_ptr<Main::Session> _session;
	std::unique_ptr<MTP::Sender> _api;
	rpl::variable<UpdateStatus> _status;
	DocumentData *_document = nullptr;
	QString _version;
	base::Timer _checkTimer;
	base::Timer _progressTimer;
	rpl::lifetime _lifetime;

};

base::weak_ptr<Updater> Instance;

Updater::Updater(not_null<Main::Domain*> domain)
: _checkTimer([=] { check(); })
, _progressTimer([=] { progress(); }) {
	// The program that was replaced last time, in use until it had closed.
	QFile::remove(ExecutablePath() + u".old"_q);

	domain->activeSessionChanges(
	) | rpl::on_next([=](Main::Session *session) {
		setSession(session);
	}, _lifetime);
}

void Updater::setSession(Main::Session *session) {
	if (_session.get() == session) {
		return;
	}
	_progressTimer.cancel();
	_document = nullptr;
	_api = nullptr;
	_session = base::make_weak(session);
	if (_status.current().state != UpdateState::Ready) {
		_status = UpdateStatus();
	}
	if (session) {
		_api = std::make_unique<MTP::Sender>(&session->mtp());
		_checkTimer.callOnce(kFirstCheck);
	} else {
		_checkTimer.cancel();
	}
}

void Updater::check() {
	const auto state = _status.current().state;
	if (!_session
		|| state == UpdateState::Checking
		|| state == UpdateState::Downloading
		|| state == UpdateState::Ready) {
		return;
	}
	_checkTimer.callOnce(kCheckEach);
	_status = UpdateStatus{ .state = UpdateState::Checking };
	resolve();
}

void Updater::resolve() {
	const auto owner = &_session->data();
	if (const auto channel = owner->channelLoaded(ChannelId(kChannelId))
		; channel && channel->accessHash()) {
		search(channel);
		return;
	}
	_api->request(MTPcontacts_ResolveUsername(
		MTP_flags(0),
		MTP_string(kChannelName.utf16()),
		MTP_string()
	)).done([=](const MTPcontacts_ResolvedPeer &result) {
		const auto &data = result.data();
		owner->processUsers(data.vusers());
		owner->processChats(data.vchats());
		const auto peerId = peerFromMTP(data.vpeer());
		const auto channel = (peerId == peerFromChannel(ChannelId(kChannelId)))
			? owner->channelLoaded(ChannelId(kChannelId))
			: nullptr;
		if (channel) {
			search(channel);
		} else {
			fail(u"another channel has the name"_q);
		}
	}).fail([=](const MTP::Error &error) {
		fail(error.type());
	}).send();
}

void Updater::search(not_null<ChannelData*> channel) {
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
		MTP_int(kSearchLimit),
		MTP_int(0), // max_id
		MTP_int(0), // min_id
		MTP_long(0) // hash
	)).done([=](const MTPmessages_Messages &result) {
		found(result);
	}).fail([=](const MTP::Error &error) {
		fail(error.type());
	}).send();
}

void Updater::found(const MTPmessages_Messages &result) {
	const auto owner = &_session->data();
	auto best = (DocumentData*)nullptr;
	auto origin = FullMsgId();
	auto version = QString::fromLatin1(kVersion);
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
			if (!document
				|| item->history()->peer->id != peerFromChannel(ChannelId(kChannelId))) {
				continue;
			}
			const auto candidate = VersionFromName(document->filename());
			if (!candidate.isEmpty() && Newer(candidate, version)) {
				best = document;
				origin = item->fullId();
				version = candidate;
			}
		}
	});
	if (best) {
		download(best, origin, version);
	} else {
		_status = UpdateStatus();
	}
}

void Updater::download(
		not_null<DocumentData*> document,
		FullMsgId origin,
		const QString &version) {
	const auto folder = cWorkingDir() + u"tdata/program-update/"_q;
	if (!QDir().mkpath(folder)) {
		fail(u"no download folder"_q);
		return;
	}
	const auto path = folder + u"ProGram-%1.part"_q.arg(version);
	for (const auto &entry : QDir(folder).entryInfoList(QDir::Files)) {
		if (entry.absoluteFilePath() != QFileInfo(path).absoluteFilePath()) {
			QFile::remove(entry.absoluteFilePath());
		}
	}
	_document = document;
	_version = version;
	_status = UpdateStatus{
		.state = UpdateState::Downloading,
		.version = version,
	};
	if (QFileInfo(path).size() == document->size) {
		downloaded();
		return;
	}
	QFile::remove(path);
	document->save(Data::FileOrigin(origin), path);
	_progressTimer.callEach(kProgressEach);
}

void Updater::progress() {
	if (!_document) {
		_progressTimer.cancel();
	} else if (_document->loading()) {
		_status = UpdateStatus{
			.state = UpdateState::Downloading,
			.version = _version,
			.percent = int(_document->progress() * 100),
		};
	} else {
		_progressTimer.cancel();
		downloaded();
	}
}

void Updater::downloaded() {
	const auto version = _version;
	const auto size = _document ? _document->size : 0;
	const auto from = cWorkingDir()
		+ u"tdata/program-update/ProGram-%1.part"_q.arg(version);
	const auto to = ExecutablePath() + u".new"_q;
	_document = nullptr;
	if (!size || QFileInfo(from).size() != size) {
		fail(u"the download is not complete"_q);
		return;
	}
	const auto weak = base::make_weak(this);
	crl::async([=] {
		const auto good = Unpack(from, to, version);
		QFile::remove(from);
		crl::on_main(weak, [=] {
			if (!good) {
				fail(u"the file is not signed by ProGram "
					"or the folder is read only"_q);
				return;
			}
			_version = version;
			_status = UpdateStatus{
				.state = UpdateState::Ready,
				.version = version,
			};
			if (const auto window = Core::App().activePrimaryWindow()) {
				window->showToast(
					u"גרסה %1 של ProGram מוכנה. "
					"היא תותקן בהפעלה מחדש מהתפריט."_q.arg(version));
			}
		});
	});
}

void Updater::fail(const QString &reason) {
	LOG(("ProGram Update: %1").arg(reason));
	_progressTimer.cancel();
	_document = nullptr;
	_status = UpdateStatus{ .state = UpdateState::Failed };
	if (_session) {
		_checkTimer.callOnce(kRetryAfterFail);
	}
}

void Updater::install() {
	const auto path = ExecutablePath();
	const auto fresh = path + u".new"_q;
	const auto old = path + u".old"_q;
	QFile::remove(old);

	// A running program can't be overwritten, but it can be renamed.
	if (!QFile::exists(fresh) || !QFile::rename(path, old)) {
		fail(u"could not replace the program"_q);
		return;
	}
	if (!QFile::rename(fresh, path)) {
		QFile::rename(old, path);
		fail(u"could not put the new program in place"_q);
		return;
	}
	cSetRestarting(true);
	Core::Quit();
}

} // namespace

void StartUpdater(
		not_null<Main::Domain*> domain,
		rpl::lifetime &lifetime) {
	Instance = base::make_weak(lifetime.make_state<Updater>(domain));
}

rpl::producer<QString> UpdateMenuText() {
	const auto updater = Instance.get();
	if (!updater) {
		return rpl::single(u"עדכוני ProGram"_q);
	}
	return updater->statusValue(
	) | rpl::map([](const UpdateStatus &status) {
		switch (status.state) {
		case UpdateState::Checking: return u"בודק עדכון…"_q;
		case UpdateState::Downloading:
			return u"מוריד עדכון %1 · %2%"_q.arg(
				status.version).arg(status.percent);
		case UpdateState::Ready:
			return u"הפעלה מחדש לגרסה %1"_q.arg(status.version);
		case UpdateState::Failed: return u"העדכון נכשל · לנסות שוב"_q;
		case UpdateState::None: break;
		}
		return u"בדיקת עדכון · %1"_q.arg(QString::fromLatin1(kVersion));
	});
}

void UpdateMenuClicked() {
	const auto updater = Instance.get();
	if (!updater) {
		return;
	} else if (updater->status().state != UpdateState::Ready) {
		updater->check();
		return;
	}
	const auto window = Core::App().activePrimaryWindow();
	if (!window) {
		return;
	}
	window->show(Ui::MakeConfirmBox({
		.text = u"להפעיל מחדש ולעבור לגרסה %1?"_q.arg(
			updater->status().version),
		.confirmed = crl::guard(updater, [=](Fn<void()> close) {
			close();
			updater->install();
		}),
		.confirmText = u"הפעלה מחדש"_q,
	}));
}

} // namespace Program
