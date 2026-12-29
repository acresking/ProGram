// The common look of ProGram's windows: Telegram's own box with a search
// field, tabs and a list of rows, all in the colors of the current theme.
#pragma once

#include "base/timer.h"
#include "ui/style/style_core.h"
#include "ui/text/text_entity.h"


namespace Ui {
class GenericBox;
class InputField;
class RpWidget;
class SettingsSlider;
class VerticalLayout;
} // namespace Ui

namespace Program {

class Screen final {
public:
	struct Descriptor {
		QString title;
		QString placeholder; // No search field when empty.
		std::vector<QString> tabs;
		Fn<void(not_null<Screen*>)> build;
	};
	Screen(not_null<Ui::GenericBox*> box, Descriptor &&descriptor);
	~Screen();

	[[nodiscard]] not_null<Ui::GenericBox*> box() const {
		return _box;
	}
	[[nodiscard]] not_null<Ui::VerticalLayout*> list() const {
		return _list;
	}
	[[nodiscard]] const QString &query() const {
		return _query; // Lower case, single spaces.
	}
	[[nodiscard]] int tab() const {
		return _tab;
	}
	void clearQuery();

	// Builds the list again, but not from inside of a click of its own row.
	void refresh();
	void openTop(); // The same, and from the top of the list.

	struct Row {
		QString title;
		QString about;
		QString value;
		bool accent = false; // The value is what matters in this row.
	};
	void row(Row &&row, Fn<void()> clicked = nullptr);
	void back(const QString &text, Fn<void()> clicked);
	void button(
		const QString &text,
		const style::icon *icon,
		Fn<void()> clicked);
	void subtitle(const QString &text);
	void text(const TextWithEntities &text);
	void note(const QString &text);
	void separator();

	// For the design check (program_preview.h).
	[[nodiscard]] static Screen *Last();
	void show(int tab, const QString &query);
	void click(int index);


private:
	void rebuild();

	const not_null<Ui::GenericBox*> _box;
	const Fn<void(not_null<Screen*>)> _build;
	Ui::InputField *_field = nullptr;
	Ui::SettingsSlider *_tabs = nullptr;
	Ui::VerticalLayout *_list = nullptr;
	base::Timer _timer;
	QString _query;
	int _tab = 0;
	bool _scheduled = false;
	bool _toTop = false;

};

[[nodiscard]] not_null<Screen*> MakeScreen(
	not_null<Ui::GenericBox*> box,
	Screen::Descriptor &&descriptor);

[[nodiscard]] QString Money(float64 value);

} // namespace Program
