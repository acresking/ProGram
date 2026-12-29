#include "program/program_perks_box.h"

#include "base/weak_qptr.h"
#include "base/flat_set.h"
#include "lang/lang_keys.h"
#include "settings.h"
#include "ui/layers/generic_box.h"
#include "ui/text/text_utilities.h"
#include "ui/ui_utility.h"
#include "ui/vertical_list.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/checkbox.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/vertical_layout.h"

#include "styles/style_boxes.h"
#include "styles/style_layers.h"
#include "styles/style_settings.h"
#include "styles/style_widgets.h"

#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

namespace Program {
namespace {

constexpr auto kBase = "https://raw.githubusercontent.com/"
	"acresking/ProGram/perks-data/"_cs;
constexpr auto kMaxSize = 8 * 1024 * 1024;
constexpr auto kShowLimit = 60;

struct Named {
	QString id;
	QString name;
};

struct Benefit {
	QString title;
	QString description;
	QString discount;
	QString coupon;
	QString url;
	QString expires;
	QStringList clubs;
	QStringList categories;
	QString search;
};

struct State {
	std::vector<Named> clubs;
	std::vector<Named> categories;
	std::vector<Benefit> benefits;
	base::flat_set<QString> mine;
	QString category; // Empty: the list of categories.
	QString query;
	bool all = false; // All the benefits, not a single category.
	bool choosing = false; // Choosing my clubs.
	bool onlyMine = false;
	bool failed = false;
	bool scheduled = false;
	QString date;
};

[[nodiscard]] QString MinePath() {
	return cWorkingDir() + u"tdata/program_perks_clubs"_q;
}

[[nodiscard]] QString CachePath(const QString &name) {
	return cWorkingDir() + u"tdata/program_perks_"_q + name;
}

[[nodiscard]] QByteArray ReadFile(const QString &path) {
	auto file = QFile(path);
	return (file.open(QIODevice::ReadOnly) && file.size() <= kMaxSize)
		? file.readAll()
		: QByteArray();
}

void WriteFile(const QString &path, const QByteArray &data) {
	auto file = QFile(path);
	if (file.open(QIODevice::WriteOnly)) {
		file.write(data);
	}
}

[[nodiscard]] QStringList Strings(const QJsonValue &value) {
	auto result = QStringList();
	for (const auto &entry : value.toArray()) {
		result.push_back(entry.toString());
	}
	return result;
}

[[nodiscard]] std::vector<Named> ParseNamed(const QJsonValue &value) {
	auto result = std::vector<Named>();
	for (const auto &entry : value.toArray()) {
		const auto object = entry.toObject();
		result.push_back({
			.id = object.value(u"id"_q).toString(),
			.name = object.value(u"name"_q).toString(),
		});
	}
	return result;
}

[[nodiscard]] QString NameOf(
		const std::vector<Named> &list,
		const QString &id) {
	const auto i = ranges::find(list, id, &Named::id);
	return (i != end(list)) ? i->name : QString();
}

bool ParseCatalog(State &state, const QByteArray &data) {
	const auto root = QJsonDocument::fromJson(data).object();
	auto clubs = ParseNamed(root.value(u"clubs"_q));
	auto categories = ParseNamed(root.value(u"categories"_q));
	if (clubs.empty() || categories.empty()) {
		return false;
	}
	state.clubs = std::move(clubs);
	state.categories = std::move(categories);
	return true;
}

bool ParseBenefits(State &state, const QByteArray &data) {
	const auto root = QJsonDocument::fromJson(data).object();
	auto list = std::vector<Benefit>();
	for (const auto &entry : root.value(u"benefits"_q).toArray()) {
		const auto object = entry.toObject();
		const auto text = [&](const QString &key) {
			return object.value(key).toString().simplified();
		};
		auto benefit = Benefit{
			.title = text(u"title"_q),
			.description = text(u"description"_q),
			.discount = text(u"discount"_q),
			.coupon = text(u"coupon"_q),
			.url = text(u"url"_q),
			.expires = text(u"expires"_q).left(10),
			.clubs = Strings(object.value(u"clubs"_q)),
			.categories = Strings(object.value(u"categories"_q)),
		};
		if (benefit.title.isEmpty()) {
			continue;
		}
		benefit.search = (benefit.title
			+ ' '
			+ benefit.description
			+ ' '
			+ text(u"merchant"_q)).toLower();
		list.push_back(std::move(benefit));
	}
	if (list.empty()) {
		return false;
	}
	state.benefits = std::move(list);
	state.date = root.value(u"generated"_q).toString().left(10);
	return true;
}

[[nodiscard]] bool Fits(const State &state, const Benefit &benefit) {
	if (!state.category.isEmpty()
		&& !benefit.categories.contains(state.category)) {
		return false;
	} else if (state.onlyMine
		&& !ranges::any_of(benefit.clubs, [&](const QString &id) {
			return state.mine.contains(id);
		})) {
		return false;
	}
	for (const auto &word : state.query.split(' ', Qt::SkipEmptyParts)) {
		if (!benefit.search.contains(word)) {
			return false;
		}
	}
	return true;
}

[[nodiscard]] TextWithEntities BenefitText(
		const State &state,
		const Benefit &benefit) {
	const auto web = benefit.url.startsWith(u"https://"_q)
		|| benefit.url.startsWith(u"http://"_q);
	auto result = web
		? tr::link(benefit.title, benefit.url)
		: tr::bold(benefit.title);
	auto details = QStringList();
	for (const auto &id : benefit.clubs) {
		if (const auto name = NameOf(state.clubs, id); !name.isEmpty()) {
			details.push_back(name);
		}
	}
	if (!benefit.discount.isEmpty()) {
		details.push_back(benefit.discount);
	}
	if (!benefit.expires.isEmpty()) {
		details.push_back(u"בתוקף עד %1"_q.arg(benefit.expires));
	}
	if (!details.isEmpty()) {
		result.append('\n').append(details.join(u" · "_q));
	}
	if (!benefit.coupon.isEmpty()) {
		result.append('\n').append(u"קוד קופון: "_q).append(
			tr::bold(benefit.coupon));
	}
	if (!benefit.description.isEmpty()
		&& benefit.description != benefit.title) {
		const auto &full = benefit.description;
		result.append('\n').append((full.size() > 220)
			? (full.left(220) + u"…"_q)
			: full);
	}
	return result;
}

} // namespace

void PerksBox(not_null<Ui::GenericBox*> box) {
	const auto state = box->lifetime().make_state<State>();
	const auto saved = QString::fromUtf8(ReadFile(MinePath()));
	for (const auto &id : saved.split('\n', Qt::SkipEmptyParts)) {
		state->mine.emplace(id);
	}
	state->onlyMine = !state->mine.empty();

	box->setTitle(rpl::single(u"הטבות"_q));
	box->setWidth(st::boxWideWidth);
	box->setMinHeight(st::boxWideWidth);

	const auto top = box->setPinnedToTopContent(
		object_ptr<Ui::VerticalLayout>(box));
	const auto field = top->add(
		object_ptr<Ui::InputField>(
			top,
			st::defaultInputField,
			rpl::single(u"חיפוש הטבה, עסק או מועדון"_q)),
		st::boxRowPadding);
	box->setFocusCallback([=] { field->setFocusFast(); });

	const auto list = box->verticalLayout();
	const auto rebuild = box->lifetime().make_state<Fn<void()>>();

	// Buttons ask for a rebuild from their own click, so it can't be now.
	const auto refresh = [=] {
		if (std::exchange(state->scheduled, true)) {
			return;
		}
		Ui::PostponeCall(box, [=] {
			state->scheduled = false;
			(*rebuild)();
		});
	};
	const auto button = [=](const QString &text, Fn<void()> callback) {
		list->add(object_ptr<Ui::SettingsButton>(
			list,
			rpl::single(text),
			st::settingsButtonNoIcon
		))->setClickedCallback([=] {
			callback();
			refresh();
		});
	};
	const auto note = [=](const QString &text) {
		list->add(
			object_ptr<Ui::FlatLabel>(
				list,
				rpl::single(text),
				st::boxDividerLabel),
			st::boxRowPadding);
		Ui::AddSkip(list);
	};

	const auto showClubs = [=] {
		button(u"סיום"_q, [=] {
			state->choosing = false;
			state->onlyMine = !state->mine.empty();
			field->clear();
		});
		Ui::AddSkip(list);
		for (const auto &club : state->clubs) {
			if (!state->query.isEmpty()
				&& !club.name.toLower().contains(state->query)) {
				continue;
			}
			const auto id = club.id;
			list->add(
				object_ptr<Ui::Checkbox>(
					list,
					club.name,
					state->mine.contains(id),
					st::defaultBoxCheckbox),
				st::boxRowPadding + QMargins(0, 0, 0, st::boxLittleSkip)
			)->checkedChanges() | rpl::on_next([=](bool checked) {
				if (checked) {
					state->mine.emplace(id);
				} else {
					state->mine.remove(id);
				}
				auto ids = QStringList();
				for (const auto &mine : state->mine) {
					ids.push_back(mine);
				}
				WriteFile(MinePath(), ids.join('\n').toUtf8());
			}, list->lifetime());
		}
	};
	const auto showCategories = [=] {
		const auto count = [=](const QString &category) {
			auto copy = State();
			copy.category = category;
			copy.mine = state->mine;
			copy.onlyMine = state->onlyMine;
			return int(ranges::count_if(
				state->benefits,
				[&](const Benefit &benefit) { return Fits(copy, benefit); }));
		};
		button(
			(state->mine.empty()
				? u"בחירת המועדונים שלי"_q
				: u"המועדונים שלי · %1"_q.arg(int(state->mine.size()))),
			[=] { state->choosing = true; });
		if (!state->mine.empty()) {
			button(
				(state->onlyMine
					? u"מוצג: רק המועדונים שלי"_q
					: u"מוצג: כל המועדונים"_q),
				[=] { state->onlyMine = !state->onlyMine; });
		}
		Ui::AddSkip(list);
		Ui::AddDivider(list);
		Ui::AddSkip(list);
		button(
			u"כל ההטבות · %1"_q.arg(count(QString())),
			[=] { state->all = true; });
		for (const auto &category : state->categories) {
			if (const auto amount = count(category.id)) {
				const auto id = category.id;
				button(
					category.name + u" · %1"_q.arg(amount),
					[=] { state->category = id; });
			}
		}
		Ui::AddSkip(list);
		note(u"עודכן ב־%1"_q.arg(state->date));
	};
	const auto showBenefits = [=] {
		button(u"חזרה לקטגוריות"_q, [=] {
			state->category = QString();
			state->all = false;
			field->clear();
		});
		Ui::AddSkip(list);
		auto shown = 0;
		auto total = 0;
		for (const auto &benefit : state->benefits) {
			if (!Fits(*state, benefit) || ++total > kShowLimit) {
				continue;
			}
			++shown;
			const auto label = list->add(
				object_ptr<Ui::FlatLabel>(
					list,
					rpl::single(BenefitText(*state, benefit)),
					st::boxLabel),
				st::boxRowPadding);
			label->setSelectable(true);
			Ui::AddSkip(list);
			Ui::AddDivider(list);
			Ui::AddSkip(list);
		}
		if (!total) {
			note(u"לא נמצאו הטבות מתאימות."_q);
		} else if (shown < total) {
			note(u"מוצגות %1 מתוך %2. אפשר לצמצם בחיפוש."_q.arg(
				shown).arg(total));
		}
	};
	*rebuild = [=] {
		list->clear();
		if (state->benefits.empty() || state->clubs.empty()) {
			note(state->failed
				? u"לא ניתן לטעון את ההטבות. כדאי לבדוק את החיבור לרשת."_q
				: u"טוען הטבות…"_q);
		} else if (state->choosing) {
			showClubs();
		} else if (state->all
			|| !state->category.isEmpty()
			|| !state->query.isEmpty()) {
			showBenefits();
		} else {
			showCategories();
		}
		list->resizeToWidth(st::boxWideWidth);
	};

	field->changes(
	) | rpl::on_next([=] {
		state->query = field->getLastText().toLower().simplified();
		refresh();
	}, field->lifetime());

	// What was saved last time is shown at once and then replaced.
	ParseCatalog(*state, ReadFile(CachePath(u"catalog.json"_q)));
	ParseBenefits(*state, ReadFile(CachePath(u"benefits.json"_q)));

	const auto network = Ui::CreateChild<QNetworkAccessManager>(box.get());
	const auto load = [=](
			const QString &name,
			bool (*parse)(State &, const QByteArray &)) {
		auto request = QNetworkRequest(QUrl(kBase.utf16() + name));
		request.setTransferTimeout(30000);
		const auto reply = network->get(request);
		QObject::connect(reply, &QNetworkReply::finished, box.get(), [=] {
			const auto data = (reply->error() == QNetworkReply::NoError)
				? reply->read(kMaxSize)
				: QByteArray();
			reply->deleteLater();
			if (!data.isEmpty() && parse(*state, data)) {
				WriteFile(CachePath(name), data);
			} else {
				state->failed = true;
			}
			// Not under the user's hands while clubs are being chosen.
			if (!state->choosing) {
				refresh();
			}
		});
	};
	load(u"catalog.json"_q, &ParseCatalog);
	load(u"benefits.json"_q, &ParseBenefits);

	(*rebuild)();
	box->addButton(tr::lng_close(), [=] { box->closeBox(); });
}

} // namespace Program
