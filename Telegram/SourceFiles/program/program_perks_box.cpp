#include "program/program_perks_box.h"

#include "core/click_handler_types.h"
#include "program/program_store.h"
#include "program/program_ui.h"
#include "ui/layers/generic_box.h"
#include "ui/text/text_utilities.h"

#include "styles/style_menu_icons.h"

#include <QtCore/QDate>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtGui/QClipboard>
#include <QtGui/QGuiApplication>

namespace Program {
namespace {

constexpr auto kShowLimit = 80;

enum Tab {
	kForMe,
	kAll,
	kSaved,
	kClubs,
};

struct Club {
	QString id;
	QString name;
	QString search;
	QStringList parents;
};

struct Category {
	QString id;
	QString name;
};

struct Benefit {
	QJsonObject source;
	QString id;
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
	std::vector<Club> clubs;
	std::vector<Category> categories;
	std::vector<Benefit> benefits;
	std::optional<Benefit> opened;
	QString category;
	QString date;
	int loaded = 0;
};

[[nodiscard]] QString DateText(const QString &iso) {
	const auto date = QDate::fromString(iso.left(10), Qt::ISODate);
	return date.isValid() ? date.toString(u"dd.MM.yyyy"_q) : iso;
}

[[nodiscard]] Benefit ParseBenefit(const QJsonObject &object) {
	const auto text = [&](const QString &key) {
		return object.value(key).toString().simplified();
	};
	auto result = Benefit{
		.source = object,
		.id = text(u"id"_q),
		.title = text(u"title"_q),
		.description = object.value(u"description"_q).toString().trimmed(),
		.discount = text(u"discount"_q),
		.coupon = text(u"coupon"_q),
		.url = text(u"url"_q),
		.expires = text(u"expires"_q).left(10),
		.clubs = StringsOf(object.value(u"clubs"_q)),
		.categories = StringsOf(object.value(u"categories"_q)),
	};
	const auto all = result.title
		+ ' '
		+ result.description
		+ ' '
		+ text(u"merchant"_q);
	result.search = all.toLower();
	return result;
}

void ParseCatalog(State &state, const QByteArray &data) {
	const auto root = QJsonDocument::fromJson(data).object();
	const auto clubs = root.value(u"clubs"_q).toArray();
	const auto categories = root.value(u"categories"_q).toArray();
	if (clubs.isEmpty() || categories.isEmpty()) {
		return;
	}
	state.clubs.clear();
	state.categories.clear();
	for (const auto &entry : clubs) {
		const auto object = entry.toObject();
		const auto name = object.value(u"name"_q).toString();
		const auto words = StringsOf(object.value(u"words"_q)).join(' ');
		const auto all = name + ' ' + words;
		state.clubs.push_back({
			.id = object.value(u"id"_q).toString(),
			.name = name,
			.search = all.toLower(),
			.parents = StringsOf(object.value(u"parents"_q)),
		});
	}
	for (const auto &entry : categories) {
		const auto object = entry.toObject();
		state.categories.push_back({
			.id = object.value(u"id"_q).toString(),
			.name = object.value(u"name"_q).toString(),
		});
	}
}

void ParseBenefits(State &state, const QByteArray &data) {
	const auto root = QJsonDocument::fromJson(data).object();
	const auto list = root.value(u"benefits"_q).toArray();
	if (list.isEmpty()) {
		return;
	}
	const auto today = QDate::currentDate().toString(Qt::ISODate);
	state.benefits.clear();
	for (const auto &entry : list) {
		auto benefit = ParseBenefit(entry.toObject());
		const auto over = !benefit.expires.isEmpty()
			&& (benefit.expires < today);
		if (!benefit.title.isEmpty() && !over) {
			state.benefits.push_back(std::move(benefit));
		}
	}
	state.date = root.value(u"generated"_q).toString();
}

// A co-brand card also gives what its issuer gives.
[[nodiscard]] base::flat_set<QString> MyClubs(const State &state) {
	auto result = base::flat_set<QString>();
	const auto mine = StringsOf(Setting(u"clubs"_q));
	for (const auto &id : mine) {
		result.emplace(id);
		const auto i = ranges::find(state.clubs, id, &Club::id);
		if (i != end(state.clubs)) {
			for (const auto &parent : i->parents) {
				result.emplace(parent);
			}
		}
	}
	return result;
}

[[nodiscard]] bool HasWords(const QString &text, const QString &query) {
	const auto words = query.split(' ', Qt::SkipEmptyParts);
	return ranges::all_of(words, [&](const QString &word) {
		return text.contains(word);
	});
}

[[nodiscard]] QString ClubNames(const State &state, const Benefit &benefit) {
	auto result = QStringList();
	for (const auto &id : benefit.clubs) {
		const auto i = ranges::find(state.clubs, id, &Club::id);
		if (i != end(state.clubs)) {
			result.push_back(i->name);
		}
	}
	return result.join(u", "_q);
}

void ShowOpened(not_null<Screen*> screen, not_null<State*> state) {
	const auto benefit = *state->opened;
	screen->back(u"חזרה"_q, [=] {
		state->opened = std::nullopt;
		screen->openTop();
	});
	auto text = tr::bold(benefit.title);
	const auto line = [&](const QString &name, const QString &value) {
		if (!value.isEmpty()) {
			text.append('\n').append(name).append(tr::bold(value));
		}
	};
	line(u"הנחה: "_q, benefit.discount);
	line(u"מועדונים: "_q, ClubNames(*state, benefit));
	line(
		u"בתוקף עד: "_q,
		benefit.expires.isEmpty() ? QString() : DateText(benefit.expires));
	line(u"קוד קופון: "_q, benefit.coupon);
	if (!benefit.description.isEmpty()
		&& benefit.description != benefit.title) {
		text.append(u"\n\n"_q).append(benefit.description);
	}
	screen->text(text);
	if (!benefit.coupon.isEmpty()) {
		screen->button(u"העתקת הקוד"_q, &st::menuIconCopy, [=] {
			QGuiApplication::clipboard()->setText(benefit.coupon);
			screen->box()->showToast(u"הקוד הועתק"_q);
		});
	}
	if (benefit.url.startsWith(u"https://"_q)
		|| benefit.url.startsWith(u"http://"_q)) {
		screen->button(u"פתיחה באתר"_q, &st::menuIconLink, [=] {
			UrlClickHandler::Open(benefit.url);
		});
	}
	const auto saved = Setting(u"fav"_q).toObject().contains(benefit.id);
	screen->button(
		saved ? u"הסרה מהשמורים"_q : u"שמירה"_q,
		saved ? &st::menuIconUnfave : &st::menuIconFave,
		[=] {
			auto now = Setting(u"fav"_q).toObject();
			if (saved) {
				now.remove(benefit.id);
			} else {
				now.insert(benefit.id, benefit.source);
			}
			SetSetting(u"fav"_q, now);
			screen->refresh();
		});
}

void ShowList(
		not_null<Screen*> screen,
		not_null<State*> state,
		const std::vector<const Benefit*> &list) {
	auto shown = 0;
	for (const auto benefit : list) {
		if (++shown > kShowLimit) {
			break;
		}
		auto about = QStringList();
		if (const auto clubs = ClubNames(*state, *benefit)
			; !clubs.isEmpty()) {
			about.push_back(clubs);
		}
		if (!benefit->coupon.isEmpty()) {
			about.push_back(u"קוד קופון"_q);
		}
		if (!benefit->expires.isEmpty()) {
			about.push_back(u"עד "_q + DateText(benefit->expires));
		}
		const auto copy = *benefit;
		screen->row({
			.title = benefit->title,
			.about = about.join(u" · "_q),
			.value = (benefit->discount.size() <= 8)
				? benefit->discount
				: QString(),
			.accent = true,
		}, [=] {
			state->opened = copy;
			screen->openTop();
		});
	}
	if (list.empty()) {
		screen->note(u"לא נמצאו הטבות מתאימות."_q);
	} else if (int(list.size()) > kShowLimit) {
		screen->note(u"מוצגות %1 מתוך %2. אפשר לצמצם בחיפוש."_q.arg(
			kShowLimit).arg(int(list.size())));
	}
}

void ShowClubs(not_null<Screen*> screen, not_null<State*> state) {
	const auto mine = StringsOf(Setting(u"clubs"_q));
	screen->note(u"לחיצה מוסיפה מועדון או כרטיס, ולחיצה נוספת מסירה."_q);
	const auto show = [&](bool chosen) {
		for (const auto &club : state->clubs) {
			if (mine.contains(club.id) != chosen
				|| !HasWords(club.search, screen->query())) {
				continue;
			}
			const auto id = club.id;
			screen->row({
				.title = club.name,
				.value = chosen ? u"✓ שלי"_q : QString(),
				.accent = true,
			}, [=] {
				auto now = StringsOf(Setting(u"clubs"_q));
				if (!now.removeAll(id)) {
					now.push_back(id);
				}
				SetSetting(u"clubs"_q, QJsonArray::fromStringList(now));
				screen->refresh();
			});
		}
	};
	show(true);
	show(false);
}

void Build(not_null<Screen*> screen, not_null<State*> state) {
	if (state->opened) {
		ShowOpened(screen, state);
		return;
	} else if (state->clubs.empty() || state->benefits.empty()) {
		screen->note((state->loaded < 2)
			? u"טוען הטבות…"_q
			: u"לא ניתן לטעון את ההטבות. כדאי לבדוק את החיבור לרשת."_q);
		return;
	} else if (screen->tab() == kClubs) {
		ShowClubs(screen, state);
		return;
	}
	auto saved = std::vector<Benefit>();
	auto list = std::vector<const Benefit*>();
	if (screen->tab() == kSaved) {
		const auto all = Setting(u"fav"_q).toObject();
		for (const auto &value : all) {
			saved.push_back(ParseBenefit(value.toObject()));
		}
		for (const auto &benefit : saved) {
			if (HasWords(benefit.search, screen->query())) {
				list.push_back(&benefit);
			}
		}
		if (saved.empty()) {
			screen->note(u"הטבות ששומרים מופיעות כאן."_q);
		} else {
			ShowList(screen, state, list);
		}
		return;
	}
	const auto mine = MyClubs(*state);
	if (screen->tab() == kForMe && mine.empty()) {
		screen->note(u"כאן מופיעות ההטבות של המועדונים והכרטיסים שלך. "
			"אפשר לבחור אותם בלשונית \"מועדונים\"."_q);
		return;
	}
	for (const auto &benefit : state->benefits) {
		const auto fits = (screen->tab() == kAll)
			|| ranges::any_of(benefit.clubs, [&](const QString &id) {
				return mine.contains(id);
			});
		if (fits && HasWords(benefit.search, screen->query())) {
			list.push_back(&benefit);
		}
	}
	if (!state->category.isEmpty()) {
		screen->back(u"חזרה לקטגוריות"_q, [=] {
			state->category = QString();
			screen->openTop();
		});
		list.erase(ranges::remove_if(list, [&](const Benefit *benefit) {
			return !benefit->categories.contains(state->category);
		}), end(list));
		ShowList(screen, state, list);
		return;
	} else if (!screen->query().isEmpty()) {
		ShowList(screen, state, list);
		return;
	}
	for (const auto &category : state->categories) {
		const auto count = int(ranges::count_if(
			list,
			[&](const Benefit *benefit) {
				return benefit->categories.contains(category.id);
			}));
		if (count > 0) {
			const auto id = category.id;
			screen->row({
				.title = category.name,
				.value = QString::number(count),
			}, [=] {
				state->category = id;
				screen->openTop();
			});
		}
	}
	screen->note(u"עודכן ב־%1"_q.arg(DateText(state->date)));
}

} // namespace

void PerksBox(not_null<Ui::GenericBox*> box) {
	const auto state = box->lifetime().make_state<State>();
	const auto lastTab = box->lifetime().make_state<int>(0);
	const auto screen = MakeScreen(box, {
		.title = u"הטבות"_q,
		.placeholder = u"חיפוש הטבה, עסק או מועדון"_q,
		.tabs = { u"בשבילי"_q, u"הכול"_q, u"שמורות"_q, u"מועדונים"_q },
		.build = [=](not_null<Screen*> screen) {
			if (std::exchange(*lastTab, screen->tab()) != screen->tab()) {
				state->opened = std::nullopt;
				state->category = QString();
			}
			Build(screen, state);
		},
	});
	const auto load = [=](
			const QString &path,
			void (*parse)(State &, const QByteArray &)) {
		LoadPublished(box.get(), path, [=](QByteArray data) {
			++state->loaded;
			parse(*state, data);
			screen->refresh();
		});
	};
	load(u"catalog.json"_q, &ParseCatalog);
	load(u"benefits.json"_q, &ParseBenefits);
}

} // namespace Program
