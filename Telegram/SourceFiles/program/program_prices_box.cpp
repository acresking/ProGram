#include "program/program_prices_box.h"

#include "program/program_store.h"
#include "program/program_ui.h"
#include "ui/layers/generic_box.h"
#include "ui/text/text_utilities.h"

#include "styles/style_menu_icons.h"

#include <QtCore/QDate>
#include <QtCore/QFile>
#include <QtCore/QHash>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QPointer>
#include <QtCore/QRegularExpression>

namespace Program {
namespace {

constexpr auto kShowLimit = 60;
constexpr auto kMaxBranches = 6;

enum Tab {
	kProducts,
	kPromos,
	kBasket,
	kBranches,
};

struct Price {
	int chain = 0;
	float64 min = 0.;
	float64 max = 0.;
	int branches = 0;
};

struct Product {
	QString code;
	QString name;
	QString about;
	QString search;
	std::vector<Price> prices; // The cheapest first.
};

struct Products {
	QStringList chainNames;
	std::vector<Product> list;
	QHash<QString, int> byCode;
	QString date;
};

struct Promo {
	int chain = 0;
	QString text;
	QString search;
	float64 price = 0.;
	float64 rate = 0.;
	float64 quantity = 0.;
	QString end;
	int club = 0;
	QStringList codes;
};

struct Promos {
	std::vector<Promo> list; // The chains take turns.
	std::map<QString, std::vector<int>> byCode;
};

struct Branch {
	QString key; // "chain id/branch id".
	QString name;
	QString city;
	QString address;
};

struct Branches {
	std::vector<Branch> list;
	std::map<QString, int> cities;
};

using BranchPrices = QHash<QString, float64>;

struct State {
	std::shared_ptr<const Products> products;
	std::shared_ptr<const Promos> promos;
	std::shared_ptr<const Branches> branches;
	base::flat_map<QString, std::shared_ptr<const BranchPrices>> prices;
	base::flat_set<QString> requested;
	QString opened; // The code of a product.
	QString city;
	bool failed = false;
	int tab = 0;
};

[[nodiscard]] Products ParseProducts(const QByteArray &data) {
	auto result = Products();
	const auto root = QJsonDocument::fromJson(data).object();
	const auto chains = root.value(u"chains"_q).toArray();
	for (const auto &chain : chains) {
		result.chainNames.push_back(
			chain.toObject().value(u"name"_q).toString());
	}
	const auto list = root.value(u"products"_q).toArray();
	result.list.reserve(list.size());
	result.byCode.reserve(list.size());
	for (const auto &value : list) {
		const auto entry = value.toArray();
		const auto brand = entry.at(2).toString().trimmed();
		const auto size = entry.at(3).toString().trimmed();
		auto product = Product{
			.code = entry.at(0).toString(),
			.name = entry.at(1).toString().simplified(),
			.about = QString(brand + ' ' + size).trimmed(),
		};
		product.search = QString(
			product.name + ' ' + brand + ' ' + product.code).toLower();
		const auto prices = entry.at(4).toArray();
		for (const auto &part : prices) {
			const auto price = part.toArray();
			const auto chain = price.at(0).toInt();
			if (chain >= 0 && chain < result.chainNames.size()) {
				product.prices.push_back({
					.chain = chain,
					.min = price.at(1).toDouble(),
					.max = price.at(2).toDouble(),
					.branches = price.at(3).toInt(),
				});
			}
		}
		if (product.prices.empty()) {
			continue;
		}
		ranges::sort(product.prices, ranges::less(), &Price::min);
		result.byCode.insert(product.code, int(result.list.size()));
		result.list.push_back(std::move(product));
	}
	result.date = root.value(u"generated"_q).toString().left(10);
	return result;
}

// Coupons a shopper can't use: personal ones, for staff and tests.
[[nodiscard]] bool Internal(const QString &text) {
	static const auto words = QStringList{
		u"טסט"_q,
		u"חד ערכי"_q,
		u"חד-ערכי"_q,
		u"ח\"ע"_q,
		u"ח''ע"_q,
		u"עובדים"_q,
		u"עובדי "_q,
		u"פשרה"_q,
		u"פיצוי"_q,
	};
	return ranges::any_of(words, [&](const QString &word) {
		return text.contains(word);
	});
}

[[nodiscard]] Promos ParsePromos(const QByteArray &data) {
	const auto root = QJsonDocument::fromJson(data).object();
	const auto list = root.value(u"promos"_q).toArray();
	const auto today = QDate::currentDate().toString(Qt::ISODate);
	auto byChain = std::map<int, std::vector<Promo>>();
	auto known = std::map<QString, std::pair<int, int>>();
	for (const auto &value : list) {
		const auto entry = value.toArray();
		auto promo = Promo{
			.chain = entry.at(0).toInt(),
			.text = entry.at(1).toString().simplified(),
			.price = entry.at(2).toDouble(),
			.rate = entry.at(3).toDouble(),
			.quantity = entry.at(4).toDouble(),
			.end = entry.at(5).toString().left(10),
			.club = entry.at(6).toInt(),
			.codes = StringsOf(entry.at(7)),
		};
		if (promo.text.isEmpty()
			|| Internal(promo.text)
			|| (!promo.end.isEmpty() && promo.end < today)) {
			continue;
		}
		const auto key = u"%1|%2|%3|%4"_q.arg(promo.chain).arg(
			promo.price).arg(promo.quantity).arg(promo.club)
			+ '|'
			+ promo.text;
		auto &chain = byChain[promo.chain];
		const auto i = known.find(key);
		if (i != end(known)) {
			chain[i->second.second].codes.append(promo.codes);
			continue;
		}
		known.emplace(key, std::pair(promo.chain, int(chain.size())));
		promo.search = promo.text.toLower();
		chain.push_back(std::move(promo));
	}
	auto result = Promos();
	for (auto index = 0, left = 1; left > 0; ++index) {
		left = 0;
		for (auto &[id, chain] : byChain) {
			if (index < int(chain.size())) {
				++left;
				result.list.push_back(std::move(chain[index]));
			}
		}
	}
	for (auto i = 0; i != int(result.list.size()); ++i) {
		auto &codes = result.list[i].codes;
		codes.removeDuplicates();
		for (const auto &code : codes) {
			result.byCode[code].push_back(i);
		}
	}
	return result;
}

[[nodiscard]] QString Plain(const QString &text) {
	static const auto other = QRegularExpression(
		u"[^\\p{L}\\p{N}]+"_q,
		QRegularExpression::UseUnicodePropertiesOption);
	auto copy = text;
	return copy.replace(other, u" "_q).trimmed();
}

// Most chains publish a town as its government code, some as text and
// some not at all, then it is looked for in the name of the branch.
[[nodiscard]] Branches ParseBranches(const QByteArray &data) {
	auto file = QFile(u":/gui/program/cities.json"_q);
	const auto towns = file.open(QIODevice::ReadOnly)
		? QJsonDocument::fromJson(file.readAll()).object()
		: QJsonObject();
	auto byName = base::flat_map<QString, QString>();
	for (auto i = towns.begin(); i != towns.end(); ++i) {
		byName.emplace(Plain(i.value().toString()), i.value().toString());
	}
	const auto find = [&](QString name) {
		if (name == u"תל אביב"_q) {
			name = u"תל אביב יפו"_q;
		}
		const auto i = byName.find(name);
		return (i != end(byName)) ? i->second : QString();
	};
	const auto findInside = [&](const QString &text) {
		const auto words = Plain(text).split(' ', Qt::SkipEmptyParts);
		for (auto length = std::min(int(words.size()), 4)
			; length > 0
			; --length) {
			for (auto i = 0; i + length <= int(words.size()); ++i) {
				const auto part = QStringList(
					words.mid(i, length)).join(' ');
				if (part.size() >= 3) {
					const auto found = find(part);
					if (!found.isEmpty()) {
						return found;
					}
				}
			}
		}
		return QString();
	};

	auto result = Branches();
	const auto root = QJsonDocument::fromJson(data).object();
	const auto chains = StringsOf(root.value(u"chains"_q));
	const auto stores = root.value(u"stores"_q).toArray();
	for (const auto &value : stores) {
		const auto entry = value.toArray();
		const auto chain = entry.at(0).toInt(-1);
		if (chain < 0 || chain >= chains.size() || !entry.at(5).toBool()) {
			continue;
		}
		auto address = entry.at(4).toString().replace(
			u", Israel"_q,
			QString()).trimmed();
		if (address.endsWith(u" 0"_q)) {
			address.chop(2);
		}
		if (address == u"unknown"_q || address.startsWith(u"http"_q)) {
			address = QString();
		}
		const auto name = entry.at(2).toString().trimmed();
		const auto raw = entry.at(3).toString().trimmed();
		auto number = false;
		const auto code = raw.toInt(&number);
		auto city = number
			? towns.value(QString::number(code)).toString()
			: (raw.isEmpty() || raw == u"unknown"_q)
			? QString()
			: find(Plain(raw));
		if (city.isEmpty() && !number && raw != u"unknown"_q) {
			city = raw;
		}
		if (city.isEmpty()) {
			city = findInside(name);
		}
		if (city.isEmpty() && address.contains(',')) {
			city = findInside(address.mid(address.lastIndexOf(',') + 1));
		}
		if (city.isEmpty()) {
			city = u"ללא עיר"_q;
		}
		++result.cities[city];
		result.list.push_back({
			.key = chains[chain] + '/' + entry.at(1).toString(),
			.name = name,
			.city = city,
			.address = address,
		});
	}
	return result;
}

[[nodiscard]] BranchPrices ParseBranch(const QByteArray &data) {
	const auto root = QJsonDocument::fromJson(data).object();
	auto result = BranchPrices();
	result.reserve(root.size());
	for (auto i = root.begin(); i != root.end(); ++i) {
		result.insert(i.key(), i.value().toDouble());
	}
	return result;
}

// The files are big, so they are parsed away from the main thread.
template <typename Parsed>
void Load(
		not_null<Screen*> screen,
		not_null<State*> state,
		const QString &path,
		Parsed (*parse)(const QByteArray &),
		Fn<void(std::shared_ptr<const Parsed>)> done) {
	const auto guard = QPointer<QObject>(screen->box().get());
	LoadPublished(screen->box().get(), path, [=](QByteArray data) {
		if (data.isEmpty()) {
			state->failed = true;
			screen->refresh();
			return;
		}
		crl::async([=] {
			auto parsed = std::make_shared<const Parsed>(parse(data));
			crl::on_main([=] {
				if (guard) {
					done(parsed);
					screen->refresh();
				}
			});
		});
	});
}

[[nodiscard]] bool HasWords(const QString &text, const QString &query) {
	const auto words = query.split(' ', Qt::SkipEmptyParts);
	return ranges::all_of(words, [&](const QString &word) {
		return text.contains(word);
	});
}

[[nodiscard]] int Quantity(const QString &code) {
	return Setting(u"basket"_q).toObject().value(code).toInt();
}

void SetQuantity(const QString &code, int quantity) {
	auto basket = Setting(u"basket"_q).toObject();
	if (quantity > 0) {
		basket.insert(code, quantity);
	} else {
		basket.remove(code);
	}
	SetSetting(u"basket"_q, basket);
}

[[nodiscard]] const Product *Find(
		not_null<State*> state,
		const QString &code) {
	const auto index = state->products->byCode.value(code, -1);
	return (index >= 0) ? &state->products->list[index] : nullptr;
}

[[nodiscard]] QString ChainName(not_null<State*> state, int chain) {
	return state->products
		? state->products->chainNames.value(chain)
		: QString();
}

[[nodiscard]] QString BranchName(
		not_null<State*> state,
		const QString &key) {
	if (state->branches) {
		const auto &list = state->branches->list;
		const auto i = ranges::find(list, key, &Branch::key);
		if (i != end(list)) {
			return i->name;
		}
	}
	return key;
}

[[nodiscard]] QString PromoAbout(
		not_null<State*> state,
		const Promo &promo) {
	auto parts = QStringList{ ChainName(state, promo.chain) };
	if (promo.club == 1) {
		parts.push_back(u"לחברי מועדון"_q);
	} else if (promo.club == 2) {
		parts.push_back(u"למחזיקי כרטיס"_q);
	}
	const auto end = QDate::fromString(promo.end, Qt::ISODate);
	if (end.isValid() && end < QDate::currentDate().addYears(1)) {
		parts.push_back(u"עד "_q + end.toString(u"dd.MM"_q));
	}
	return parts.join(u" · "_q);
}

[[nodiscard]] QString PromoValue(const Promo &promo) {
	if (promo.price > 0.) {
		return (promo.quantity > 1.)
			? u"%1 ב־%2"_q.arg(int(promo.quantity)).arg(Money(promo.price))
			: Money(promo.price);
	} else if (promo.rate >= 100.) {
		return u"מתנה"_q;
	} else if (promo.rate > 0.) {
		return QString::number(int(base::SafeRound(promo.rate))) + '%';
	}
	return QString();
}

void EnsureBranch(
		not_null<Screen*> screen,
		not_null<State*> state,
		const QString &key) {
	if (!state->requested.emplace(key).second) {
		return;
	}
	Load<BranchPrices>(
		screen,
		state,
		u"prices/store/"_q + key + u".json.gz"_q,
		&ParseBranch,
		[=](std::shared_ptr<const BranchPrices> prices) {
			state->prices[key] = prices;
		});
}

void ShowProduct(
		not_null<Screen*> screen,
		not_null<State*> state,
		const Product &product) {
	const auto code = product.code;
	screen->back(u"חזרה"_q, [=] {
		state->opened = QString();
		screen->openTop();
	});
	auto text = tr::bold(product.name);
	if (!product.about.isEmpty()) {
		text.append('\n').append(product.about);
	}
	text.append(u"\nברקוד "_q).append(code);
	screen->text(text);

	const auto quantity = Quantity(code);
	const auto change = [=](int delta) {
		SetQuantity(code, Quantity(code) + delta);
		screen->refresh();
	};
	screen->button(
		(quantity
			? u"בסל: %1 · להוסיף עוד"_q.arg(quantity)
			: u"הוספה לסל"_q),
		&st::menuIconAdd,
		[=] { change(1); });
	if (quantity) {
		screen->button(u"להוריד אחד מהסל"_q, &st::menuIconRemove, [=] {
			change(-1);
		});
	}

	screen->subtitle(u"השוואת מחירים"_q);
	for (const auto &price : product.prices) {
		const auto range = (price.max > price.min)
			? u"%1 עד %2 בין הסניפים"_q.arg(
				Money(price.min),
				Money(price.max))
			: QString();
		screen->row({
			.title = ChainName(state, price.chain),
			.about = range,
			.value = Money(price.min),
			.accent = (price.min <= product.prices.front().min),
		});
	}
	const auto mine = StringsOf(Setting(u"branches"_q));
	if (!mine.isEmpty()) {
		screen->subtitle(u"בסניפים שלי"_q);
		for (const auto &key : mine) {
			EnsureBranch(screen, state, key);
			const auto i = state->prices.find(key);
			const auto ready = (i != end(state->prices));
			const auto price = ready ? i->second->value(code) : 0.;
			screen->row({
				.title = BranchName(state, key),
				.value = !ready
					? u"טוען…"_q
					: (price > 0.)
					? Money(price)
					: u"לא נמכר"_q,
			});
		}
	}
	if (state->promos) {
		const auto i = state->promos->byCode.find(code);
		if (i != end(state->promos->byCode)) {
			screen->subtitle(u"מבצעים על המוצר"_q);
			for (const auto index : i->second) {
				const auto &promo = state->promos->list[index];
				screen->row({
					.title = promo.text,
					.about = PromoAbout(state, promo),
					.value = PromoValue(promo),
					.accent = true,
				});
			}
		}
	}
}

void ShowProducts(not_null<Screen*> screen, not_null<State*> state) {
	if (screen->query().size() < 2) {
		screen->note(u"חיפוש לפי שם, מותג או ברקוד. לחיצה על מוצר "
			"משווה מחירים בין הרשתות."_q);
		screen->note(u"%1 מוצרים · עודכן ב־%2"_q.arg(
			int(state->products->list.size())).arg(
				QDate::fromString(
					state->products->date,
					Qt::ISODate).toString(u"dd.MM.yyyy"_q)));
		return;
	}
	auto shown = 0;
	for (const auto &product : state->products->list) {
		if (!HasWords(product.search, screen->query())) {
			continue;
		} else if (++shown > kShowLimit) {
			screen->note(u"יש עוד תוצאות. אפשר לצמצם בחיפוש."_q);
			break;
		}
		auto about = QStringList();
		if (!product.about.isEmpty()) {
			about.push_back(product.about);
		}
		about.push_back(u"הכי זול: "_q
			+ ChainName(state, product.prices.front().chain));
		if (state->promos && state->promos->byCode.contains(product.code)) {
			about.push_back(u"יש מבצע"_q);
		}
		const auto code = product.code;
		screen->row({
			.title = product.name,
			.about = about.join(u" · "_q),
			.value = Money(product.prices.front().min),
			.accent = true,
		}, [=] {
			state->opened = code;
			screen->openTop();
		});
	}
	if (!shown) {
		screen->note(u"לא נמצאו מוצרים. אפשר לנסות מילה אחרת."_q);
	}
}

void ShowPromos(not_null<Screen*> screen, not_null<State*> state) {
	if (!state->promos) {
		screen->note(u"טוען מבצעים…"_q);
		return;
	}
	auto shown = 0;
	for (const auto &promo : state->promos->list) {
		if (!HasWords(promo.search, screen->query())) {
			continue;
		} else if (++shown > kShowLimit) {
			screen->note(u"יש עוד מבצעים. אפשר לצמצם בחיפוש."_q);
			break;
		}
		auto clicked = Fn<void()>();
		if (!promo.codes.isEmpty() && Find(state, promo.codes.front())) {
			clicked = [=, code = promo.codes.front()] {
				state->opened = code;
				screen->openTop();
			};
		}
		screen->row({
			.title = promo.text,
			.about = PromoAbout(state, promo),
			.value = PromoValue(promo),
			.accent = true,
		}, std::move(clicked));
	}
	if (!shown) {
		screen->note(u"לא נמצאו מבצעים. אפשר לנסות מילה אחרת."_q);
	}
}

void ShowBasket(not_null<Screen*> screen, not_null<State*> state) {
	const auto basket = Setting(u"basket"_q).toObject();
	if (basket.isEmpty()) {
		screen->note(u"הסל ריק. מוסיפים מוצר מתוך העמוד שלו, "
			"ואז הסל מושווה בין הרשתות."_q);
		return;
	}
	struct Total {
		QString name;
		float64 sum = 0.;
		int missing = 0;
		bool ready = true;
	};
	auto totals = std::vector<Total>();
	const auto mine = StringsOf(Setting(u"branches"_q));
	if (mine.isEmpty()) {
		const auto count = int(state->products->chainNames.size());
		for (auto chain = 0; chain != count; ++chain) {
			auto total = Total{ .name = ChainName(state, chain) };
			for (auto i = basket.begin(); i != basket.end(); ++i) {
				const auto product = Find(state, i.key());
				const auto price = product
					? ranges::find(product->prices, chain, &Price::chain)
					: std::vector<Price>::const_iterator();
				if (product && price != end(product->prices)) {
					total.sum += price->min * i.value().toInt();
				} else {
					++total.missing;
				}
			}
			if (total.missing < basket.size()) {
				totals.push_back(std::move(total));
			}
		}
	} else {
		for (const auto &key : mine) {
			EnsureBranch(screen, state, key);
			const auto prices = state->prices.find(key);
			auto total = Total{
				.name = BranchName(state, key),
				.ready = (prices != end(state->prices)),
			};
			if (total.ready) {
				for (auto i = basket.begin(); i != basket.end(); ++i) {
					const auto price = prices->second->value(i.key());
					if (price > 0.) {
						total.sum += price * i.value().toInt();
					} else {
						++total.missing;
					}
				}
			}
			totals.push_back(std::move(total));
		}
	}
	ranges::sort(totals, [](const Total &a, const Total &b) {
		return std::tuple(!a.ready, a.missing, a.sum)
			< std::tuple(!b.ready, b.missing, b.sum);
	});
	screen->subtitle(u"איפה הסל הכי זול"_q);
	auto shown = 0;
	for (const auto &total : totals) {
		if (++shown > 12) {
			break;
		}
		screen->row({
			.title = total.name,
			.about = total.missing
				? u"חסרים %1 מוצרים"_q.arg(total.missing)
				: QString(),
			.value = total.ready ? Money(total.sum) : u"טוען…"_q,
			.accent = (shown == 1),
		});
	}
	if (mine.isEmpty()) {
		screen->note(u"לפי המחיר הזול בכל רשת. להשוואה בין סניפים "
			"בוחרים אותם בלשונית \"סניפים\"."_q);
	}
	screen->separator();
	screen->subtitle(u"המוצרים בסל"_q);
	for (auto i = basket.begin(); i != basket.end(); ++i) {
		const auto code = i.key();
		const auto product = Find(state, code);
		screen->row({
			.title = product ? product->name : code,
			.about = product ? product->about : u"לא נמצא במחירון"_q,
			.value = u"× %1"_q.arg(i.value().toInt()),
		}, [=] {
			if (Find(state, code)) {
				state->opened = code;
				screen->openTop();
			} else {
				SetQuantity(code, 0);
				screen->refresh();
			}
		});
	}
	screen->button(u"ריקון הסל"_q, &st::menuIconDelete, [=] {
		SetSetting(u"basket"_q, QJsonObject());
		screen->openTop();
	});
}

void ShowBranches(not_null<Screen*> screen, not_null<State*> state) {
	if (!state->branches) {
		screen->note(u"טוען סניפים…"_q);
		return;
	}
	const auto mine = StringsOf(Setting(u"branches"_q));
	const auto toggle = [=](const QString &key) {
		auto now = StringsOf(Setting(u"branches"_q));
		if (!now.removeAll(key)) {
			if (now.size() >= kMaxBranches) {
				screen->box()->showToast(
					u"אפשר לבחור עד %1 סניפים"_q.arg(kMaxBranches));
				return;
			}
			now.push_back(key);
		}
		SetSetting(u"branches"_q, QJsonArray::fromStringList(now));
		screen->refresh();
	};
	const auto show = [&](const Branch &branch) {
		const auto chosen = mine.contains(branch.key);
		screen->row({
			.title = branch.name,
			.about = branch.address,
			.value = chosen ? u"✓ שלי"_q : QString(),
			.accent = true,
		}, [=, key = branch.key] { toggle(key); });
	};
	if (!state->city.isEmpty()) {
		screen->back(u"חזרה לרשימת הערים"_q, [=] {
			state->city = QString();
			screen->openTop();
		});
		for (const auto &branch : state->branches->list) {
			if (branch.city == state->city) {
				show(branch);
			}
		}
		return;
	}
	if (screen->query().isEmpty() && !mine.isEmpty()) {
		screen->subtitle(u"הסניפים שלי"_q);
		for (const auto &branch : state->branches->list) {
			if (mine.contains(branch.key)) {
				show(branch);
			}
		}
		screen->separator();
	}
	screen->subtitle(u"בחירת עיר"_q);
	auto shown = 0;
	for (const auto &[city, count] : state->branches->cities) {
		if (!HasWords(city.toLower(), screen->query())) {
			continue;
		}
		++shown;
		screen->row({
			.title = city,
			.value = QString::number(count),
		}, [=, city = city] {
			state->city = city;
			screen->clearQuery();
			screen->openTop();
		});
	}
	if (!shown) {
		screen->note(u"לא נמצאה עיר עם סניפים."_q);
	}
}

void Build(not_null<Screen*> screen, not_null<State*> state) {
	if (std::exchange(state->tab, screen->tab()) != screen->tab()) {
		state->opened = QString();
		state->city = QString();
	}
	if (!state->products) {
		screen->note(state->failed
			? u"לא ניתן לטעון את המחירים. כדאי לבדוק את החיבור לרשת."_q
			: u"טוען מחירים… בפעם הראשונה זה לוקח קצת יותר זמן."_q);
		return;
	}
	const auto product = state->opened.isEmpty()
		? nullptr
		: Find(state, state->opened);
	if (product) {
		ShowProduct(screen, state, *product);
		return;
	}
	switch (screen->tab()) {
	case kProducts: ShowProducts(screen, state); break;
	case kPromos: ShowPromos(screen, state); break;
	case kBasket: ShowBasket(screen, state); break;
	case kBranches: ShowBranches(screen, state); break;
	}
}

} // namespace

void PricesBox(not_null<Ui::GenericBox*> box) {
	const auto state = box->lifetime().make_state<State>();
	const auto screen = MakeScreen(box, {
		.title = u"מחירים בסופר"_q,
		.placeholder = u"מוצר, מבצע או עיר"_q,
		.tabs = { u"מוצרים"_q, u"מבצעים"_q, u"הסל"_q, u"סניפים"_q },
		.build = [=](not_null<Screen*> screen) { Build(screen, state); },
	});
	Load<Products>(
		screen,
		state,
		u"prices/products.json.gz"_q,
		&ParseProducts,
		[=](std::shared_ptr<const Products> data) {
			state->products = data;
		});
	Load<Promos>(
		screen,
		state,
		u"prices/promos.json.gz"_q,
		&ParsePromos,
		[=](std::shared_ptr<const Promos> data) { state->promos = data; });
	Load<Branches>(
		screen,
		state,
		u"prices/stores.json"_q,
		&ParseBranches,
		[=](std::shared_ptr<const Branches> data) {
			state->branches = data;
		});
}

} // namespace Program
