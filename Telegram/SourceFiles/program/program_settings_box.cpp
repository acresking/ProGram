#include "program/program_settings_box.h"

#include "core/file_utilities.h"
#include "data/data_channel.h"
#include "data/data_session.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "program/program_store.h"
#include "program/program_sync.h"
#include "program/program_ui.h"
#include "program/program_version.h"
#include "ui/layers/generic_box.h"
#include "ui/widgets/fields/input_field.h"
#include "window/window_session_controller.h"

#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include "styles/style_widgets.h"

#include <QtCore/QFile>
#include <QtCore/QJsonObject>

namespace Program {
namespace {

struct State {
	bool sources = false;
};

void WordsBox(not_null<Ui::GenericBox*> box) {
	box->setTitle(rpl::single(u"מילים לסינון"_q));
	const auto field = box->addRow(object_ptr<Ui::InputField>(
		box,
		st::defaultInputField,
		Ui::InputField::Mode::MultiLine,
		rpl::single(u"מילה, מילה, מילה"_q),
		Setting(u"filter_words"_q).toString(DefaultFilterWords())));
	box->setFocusCallback([=] { field->setFocusFast(); });
	box->addButton(tr::lng_settings_save(), [=] {
		SetSetting(
			u"filter_words"_q,
			field->getLastText().replace('\n', ',').trimmed());
		box->closeBox();
	});
	box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
	box->addLeftButton(rpl::single(u"ברירת מחדל"_q), [=] {
		field->setText(DefaultFilterWords());
	});
}

[[nodiscard]] QString PriorityText(int value) {
	return (value < 0)
		? u"חסום"_q
		: (value == 0)
		? u"רק אם אין אחר"_q
		: (value > 1)
		? u"מומלץ ביותר"_q
		: u"רגיל"_q;
}

void ShowSources(
		not_null<Screen*> screen,
		not_null<State*> state,
		not_null<Window::SessionController*> controller) {
	screen->back(u"חזרה"_q, [=] {
		state->sources = false;
		screen->clearQuery();
		screen->openTop();
	});
	screen->note(u"מאיזה ערוצים וקבוצות לקחת קודם שירים וסרטונים. "
		"כל לחיצה עוברת לדירוג הבא."_q);
	auto list = std::vector<not_null<ChannelData*>>();
	const auto add = [&](not_null<ChannelData*> channel) {
		if (channel->amIn()
			&& channel->name().toLower().contains(screen->query())) {
			list.push_back(channel);
		}
	};
	const auto owner = &controller->session().data();
	owner->enumerateBroadcasts(add);
	owner->enumerateGroups([&](not_null<PeerData*> peer) {
		if (const auto channel = peer->asChannel()) {
			add(channel);
		}
	});
	ranges::sort(list, [](
			not_null<ChannelData*> a,
			not_null<ChannelData*> b) {
		return a->name().localeAwareCompare(b->name()) < 0;
	});
	const auto priorities = Setting(u"priorities"_q).toObject();
	for (const auto &channel : list) {
		const auto id = QString::number(peerToChannel(channel->id).bare);
		const auto value = priorities.value(id).toInt(1);
		screen->row({
			.title = channel->name(),
			.value = PriorityText(value),
			.accent = (value != 1),
		}, [=] {
			// Normal, preferred, only if there is no other, blocked.
			const auto next = (value == 1)
				? 2
				: (value > 1)
				? 0
				: (value == 0)
				? -1
				: 1;
			auto now = Setting(u"priorities"_q).toObject();
			if (next == 1) {
				now.remove(id);
			} else {
				now.insert(id, next);
			}
			SetSetting(u"priorities"_q, now);
			screen->refresh();
		});
	}
	if (list.empty()) {
		screen->note(u"לא נמצאו ערוצים או קבוצות."_q);
	}
}

void Import(
		not_null<Screen*> screen,
		not_null<Window::SessionController*> controller) {
	const auto userId = controller->session().userId().bare;
	const auto box = screen->box();
	FileDialog::GetOpenPath(
		box.get(),
		u"קובץ הגדרות של ProGram"_q,
		u"ProGram (*.program)"_q,
		crl::guard(box, [=](FileDialog::OpenResult &&result) {
			if (result.paths.isEmpty()) {
				return;
			}
			auto file = QFile(result.paths.front());
			const auto data = file.open(QIODevice::ReadOnly)
				? file.read(32 * 1024 * 1024)
				: QByteArray();
			const auto error = ImportFile(data, userId);
			box->showToast(error.isEmpty() ? u"ההגדרות נטענו"_q : error);
			screen->refresh();
		}));
}

} // namespace

void SettingsBox(
		not_null<Ui::GenericBox*> box,
		Window::SessionController *controller) {
	const auto state = box->lifetime().make_state<State>();
	const auto screen = MakeScreen(box, {
		.title = u"הגדרות ProGram"_q,
		.placeholder = u"חיפוש ערוץ או קבוצה"_q,
		.build = [=](not_null<Screen*> screen) {
			if (controller
				&& (state->sources || !screen->query().isEmpty())) {
				state->sources = true;
				ShowSources(screen, state, controller);
				return;
			}
			const auto filter = Setting(u"filter"_q).toBool(true);
			screen->subtitle(u"מוזיקה וסרטונים"_q);
			screen->row({
				.title = u"סינון מילים גסות"_q,
				.about = u"בשמות של שירים וזמרים, מהטעינה הבאה שלהם"_q,
				.value = filter ? u"פעיל"_q : u"כבוי"_q,
				.accent = filter,
			}, [=] {
				SetSetting(u"filter"_q, !filter);
				screen->refresh();
			});
			screen->row({
				.title = u"מילים לסינון"_q,
				.about = u"עריכת הרשימה"_q,
			}, [=] {
				box->uiShow()->show(Box(WordsBox));
			});
			screen->row({
				.title = u"עדיפות מקורות"_q,
				.about = u"דירוג או חסימה של ערוצים וקבוצות"_q,
			}, [=] {
				if (controller) {
					state->sources = true;
					screen->openTop();
				}
			});
			screen->separator();
			screen->subtitle(u"סנכרון עם הטלפון"_q);
			if (SyncAvailable()) {
				const auto text = SyncText();
				screen->row({
					.title = u"סנכרון עכשיו"_q,
					.about = text.isEmpty()
						? u"מועדונים, סל, סניפים, הטבות שמורות והגדרות"_q
						: text,
				}, [=] { SyncNow(); });
				screen->row({
					.title = u"טעינת קובץ הגדרות"_q,
					.about = u"קובץ ‎.program ששותף מהטלפון"_q,
				}, [=] {
					if (controller) {
						Import(screen, controller);
					}
				});
			} else {
				screen->note(u"הסנכרון עוד לא פעיל בגרסה הזאת."_q);
			}
			screen->separator();
			screen->note(u"ProGram למחשב · גרסה %1"_q.arg(
				QString::fromLatin1(kVersion)));
		},
	});
	SyncChanges() | rpl::on_next([=] {
		screen->refresh();
	}, box->lifetime());
}

} // namespace Program
