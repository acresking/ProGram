#include "program/program_media_box.h"

#include "data/data_document.h"
#include "data/data_media_types.h"
#include "data/data_peer.h"
#include "data/data_search_controller.h"
#include "data/data_session.h"
#include "history/history.h"
#include "history/history_item.h"
#include "main/main_session.h"
#include "media/player/media_player_instance.h"
#include "mtproto/sender.h"
#include "program/program_store.h"
#include "program/program_ui.h"
#include "ui/layers/generic_box.h"
#include "ui/text/format_values.h"
#include "window/window_session_controller.h"

#include "styles/style_menu_icons.h"

#include <QtCore/QJsonObject>

namespace Program {
namespace {

struct State {
	explicit State(not_null<Main::Session*> session)
	: api(&session->mtp()) {
	}

	MTP::Sender api;
	std::vector<FullMsgId> found;
	Data::MessagePosition offset;
	int32 rate = 0;
	mtpRequestId requestId = 0;
	QString query;
	int tab = -1;
	bool finished = false;
	bool failed = false;
};

[[nodiscard]] int Priority(not_null<PeerData*> peer) {
	const auto values = Setting(u"priorities"_q).toObject();
	const auto id = QString::number(peerIsChannel(peer->id)
		? peerToChannel(peer->id).bare
		: peerToChat(peer->id).bare);
	return values.value(id).toInt(1);
}

[[nodiscard]] QString TitleOf(
		not_null<HistoryItem*> item,
		not_null<DocumentData*> document) {
	if (const auto song = document->song()) {
		if (!song->title.isEmpty()) {
			return song->title;
		}
	} else {
		const auto caption = item->originalText().text.trimmed();
		if (!caption.isEmpty()) {
			return caption.section('\n', 0, 0).left(120);
		}
	}
	const auto name = document->filename();
	return name.isEmpty()
		? (document->isSong() ? u"שיר"_q : u"סרטון"_q)
		: name;
}

} // namespace

void MediaBox(
		not_null<Ui::GenericBox*> box,
		not_null<Window::SessionController*> controller) {
	const auto session = &controller->session();
	const auto state = box->lifetime().make_state<State>(session);
	const auto request = [=](not_null<Screen*> screen) {
		if (state->requestId || state->finished) {
			return;
		}
		const auto type = (state->tab == 0)
			? Storage::SharedMediaType::MusicFile
			: Storage::SharedMediaType::Video;
		auto prepared = Api::PrepareGlobalMediaRequest(
			session,
			state->rate,
			state->offset,
			type,
			state->query);
		if (!prepared) {
			state->finished = true;
			return;
		}
		state->requestId = state->api.request(
			std::move(*prepared)
		).done([=](const MTPmessages_Messages &result) {
			state->requestId = 0;
			const auto parsed = Api::ParseGlobalMediaResult(
				session,
				result,
				false);
			if (parsed.messageIds.empty()) {
				state->finished = true;
			}
			for (const auto &position : parsed.messageIds) {
				if (!ranges::contains(state->found, position.fullId)) {
					state->found.push_back(position.fullId);
				}
			}
			state->offset = parsed.offsetPosition;
			state->rate = parsed.offsetRate;
			if (!state->rate) {
				state->finished = true;
			}
			screen->refresh();
		}).fail([=] {
			state->requestId = 0;
			state->finished = true;
			state->failed = true;
			screen->refresh();
		}).send();
	};
	const auto open = [=](FullMsgId id) {
		const auto item = session->data().message(id);
		const auto media = item ? item->media() : nullptr;
		const auto document = media ? media->document() : nullptr;
		if (!document) {
			return;
		} else if (document->isSong()) {
			::Media::Player::instance()->playPause(AudioMsgId(document, id));
		} else {
			controller->openDocument(document, true, { .id = id });
		}
	};
	const auto build = [=](not_null<Screen*> screen) {
		if (state->tab != screen->tab() || state->query != screen->query()) {
			state->tab = screen->tab();
			state->query = screen->query();
			state->api.request(base::take(state->requestId)).cancel();
			state->found.clear();
			state->offset = Data::MessagePosition();
			state->rate = 0;
			state->finished = state->failed = false;
			request(screen);
		}
		struct Entry {
			FullMsgId id;
			Screen::Row row;
			QString key;
			int priority = 0;
		};
		auto list = std::vector<Entry>();
		for (const auto &id : state->found) {
			const auto item = session->data().message(id);
			const auto media = item ? item->media() : nullptr;
			const auto document = media ? media->document() : nullptr;
			if (!document) {
				continue;
			}
			const auto peer = item->history()->peer;
			const auto priority = peer->isUser() ? 1 : Priority(peer);
			if (priority < 0) {
				continue; // Blocked by the user.
			}
			const auto song = document->song();
			const auto performer = song ? song->performer : QString();
			auto entry = Entry{ .id = id, .priority = priority };
			entry.row.title = TitleOf(item, document);
			entry.row.about = performer.isEmpty()
				? peer->name()
				: (performer + u" · "_q + peer->name());
			if (const auto duration = document->duration(); duration > 0) {
				entry.row.value = Ui::FormatDurationText(duration / 1000);
			}
			if (song && !performer.isEmpty()) {
				const auto key = entry.row.title + '|' + performer;
				entry.key = key.toLower();
			}
			list.push_back(std::move(entry));
		}
		ranges::stable_sort(list, ranges::greater(), &Entry::priority);

		// The same song from several channels: only the preferred one.
		auto known = base::flat_set<QString>();
		for (auto &entry : list) {
			if (!entry.key.isEmpty() && !known.emplace(entry.key).second) {
				continue;
			}
			screen->row(
				std::move(entry.row),
				[=, id = entry.id] { open(id); });
		}
		if (state->requestId) {
			screen->note(u"מחפש…"_q);
		} else if (state->failed) {
			screen->note(u"החיפוש נכשל. אפשר לנסות שוב בעוד רגע."_q);
		} else if (list.empty()) {
			screen->note(u"לא נמצא דבר בצ'אטים שלך."_q);
		}
		if (!state->requestId && !state->finished) {
			screen->button(u"עוד תוצאות"_q, &st::menuIconSearch, [=] {
				request(screen);
				screen->refresh();
			});
		}
	};
	[[maybe_unused]] const auto screen = MakeScreen(box, {
		.title = u"מוזיקה וסרטונים"_q,
		.placeholder = u"שיר, זמר או סרט"_q,
		.tabs = { u"מוזיקה"_q, u"סרטונים"_q },
		.build = build,
	});
}

} // namespace Program
