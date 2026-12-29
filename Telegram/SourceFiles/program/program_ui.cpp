#include "program/program_ui.h"

#include "lang/lang_keys.h"
#include "settings/settings_common.h"
#include "ui/layers/generic_box.h"
#include "ui/painter.h"
#include "ui/text/text_utilities.h"
#include "ui/ui_utility.h"
#include "ui/vertical_list.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/discrete_sliders.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/vertical_layout.h"

#include "styles/style_boxes.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"
#include "styles/style_widgets.h"

namespace Program {
namespace {

constexpr auto kTypingDelay = crl::time(250);

Screen *LastScreen = nullptr;

class RowButton final : public Ui::RippleButton {
public:
	RowButton(QWidget *parent, const Screen::Row &row, bool clickable);

	QString accessibilityName() override {
		return _name;
	}

protected:
	int resizeGetHeight(int newWidth) override;
	void paintEvent(QPaintEvent *e) override;

private:
	const QString _name;
	const bool _clickable = false;
	object_ptr<Ui::FlatLabel> _title;
	object_ptr<Ui::FlatLabel> _about = { nullptr };
	object_ptr<Ui::FlatLabel> _value = { nullptr };

};

RowButton::RowButton(
	QWidget *parent,
	const Screen::Row &row,
	bool clickable)
: RippleButton(parent, st::defaultRippleAnimation)
, _name(row.title)
, _clickable(clickable)
, _title(this, rpl::single(tr::marked(row.title)), st::boxLabel) {
	const auto pass = [](not_null<Ui::FlatLabel*> label) {
		label->setAttribute(Qt::WA_TransparentForMouseEvents);
		label->show();
	};
	pass(_title.data());
	if (!row.about.isEmpty()) {
		_about.create(this, rpl::single(row.about), st::boxDividerLabel);
		pass(_about.data());
	}
	if (!row.value.isEmpty()) {
		_value.create(
			this,
			rpl::single(row.accent
				? tr::bold(row.value)
				: tr::marked(row.value)),
			st::defaultFlatLabel);
		pass(_value.data());
	}
	if (!clickable) {
		setAttribute(Qt::WA_TransparentForMouseEvents);
	}
}

int RowButton::resizeGetHeight(int newWidth) {
	const auto &padding = st::boxRowPadding;
	const auto vertical = st::boxLittleSkip * 4 / 5;
	const auto skip = st::boxLittleSkip;
	auto available = newWidth - padding.left() - padding.right();
	if (_value) {
		_value->resizeToNaturalWidth(available / 2);
		_value->moveToRight(padding.right(), vertical, newWidth);
		available -= _value->width() + skip;
	}
	_title->resizeToWidth(available);
	_title->moveToLeft(padding.left(), vertical, newWidth);
	auto bottom = vertical + _title->height();
	if (_about) {
		_about->resizeToWidth(available);
		_about->moveToLeft(
			padding.left(),
			bottom + st::boxLittleSkip / 5,
			newWidth);
		bottom = _about->y() + _about->height();
	}
	if (_value) {
		bottom = std::max(bottom, _value->y() + _value->height());
	}
	return bottom + vertical;
}

void RowButton::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	if (_clickable && (isOver() || isDown())) {
		p.fillRect(e->rect(), st::windowBgOver);
	}
	paintRipple(p, 0, 0);
}

} // namespace

Screen::Screen(not_null<Ui::GenericBox*> box, Descriptor &&descriptor)
: _box(box)
, _build(std::move(descriptor.build))
, _timer([=] { refresh(); }) {
	box->setTitle(rpl::single(descriptor.title));
	box->setWidth(st::boxWideWidth);

	// The same height for every tab, so the window doesn't jump.
	box->setMinHeight(st::boxMaxListHeight);
	box->setMaxHeight(st::boxMaxListHeight);

	if (!descriptor.placeholder.isEmpty() || !descriptor.tabs.empty()) {
		const auto top = box->setPinnedToTopContent(
			object_ptr<Ui::VerticalLayout>(box));
		if (!descriptor.placeholder.isEmpty()) {
			_field = top->add(
				object_ptr<Ui::InputField>(
					top,
					st::defaultInputField,
					rpl::single(descriptor.placeholder)),
				st::boxRowPadding);
			_field->changes() | rpl::on_next([=] {
				const auto now = _field->getLastText().toLower().simplified();
				if (_query != now) {
					_query = now;
					_toTop = true;
					_timer.callOnce(kTypingDelay);
				}
			}, _field->lifetime());
			box->setFocusCallback([=] { _field->setFocusFast(); });
		}
		if (!descriptor.tabs.empty()) {
			_tabs = top->add(
				object_ptr<Ui::SettingsSlider>(top, st::defaultTabsSlider));
			_tabs->setSections(descriptor.tabs);
			_tabs->setActiveSectionFast(0);
			_tabs->sectionActivated() | rpl::on_next([=](int index) {
				if (_tab != index) {
					_tab = index;
					clearQuery();
					openTop();
				}
			}, _tabs->lifetime());
		}
		Ui::AddSkip(top, st::boxLittleSkip / 2);
	}
	_list = box->verticalLayout();
	LastScreen = this;
	box->addButton(tr::lng_close(), [=] { box->closeBox(); });
}

Screen::~Screen() {
	if (LastScreen == this) {
		LastScreen = nullptr;
	}
}

Screen *Screen::Last() {
	return LastScreen;
}

void Screen::show(int tab, const QString &query) {
	if (_tabs) {
		_tabs->setActiveSection(tab);
	}
	_tab = tab;
	_query = query;
	if (_field) {
		_field->setText(query);
	}
	openTop();
}

void Screen::click(int index) {
	for (auto i = 0; i != _list->count(); ++i) {
		const auto row = dynamic_cast<RowButton*>(_list->widgetAt(i).get());
		if (row && !index--) {
			row->clicked(Qt::KeyboardModifiers(), Qt::LeftButton);
			return;
		}
	}
}

void Screen::clearQuery() {
	if (_field && !_query.isEmpty()) {
		_query = QString();
		_field->clear();
	}
}

void Screen::openTop() {
	_toTop = true;
	refresh();
}

void Screen::refresh() {
	if (std::exchange(_scheduled, true)) {
		return;
	}
	Ui::PostponeCall(_box, [=] {
		_scheduled = false;
		rebuild();
	});
}

void Screen::rebuild() {
	_list->clear();
	_build(this);
	_list->resizeToWidth(st::boxWideWidth);
	if (std::exchange(_toTop, false) && _list->count() > 0) {
		Settings::ScrollToWidget(_list->widgetAt(0));
	}
}

void Screen::row(Row &&row, Fn<void()> clicked) {
	const auto button = _list->add(
		object_ptr<RowButton>(_list, row, clicked != nullptr));
	if (clicked) {
		button->setClickedCallback(std::move(clicked));
	} else {
		button->setPointerCursor(false);
	}
}

void Screen::back(const QString &text, Fn<void()> clicked) {
	button(text, &st::menuIconToMainMenu, std::move(clicked));
	separator();
}

void Screen::button(
		const QString &text,
		const style::icon *icon,
		Fn<void()> clicked) {
	const auto result = icon
		? Settings::AddButtonWithIcon(
			_list,
			rpl::single(text),
			st::settingsButton,
			{ icon })
		: Settings::AddButtonWithIcon(
			_list,
			rpl::single(text),
			st::settingsButtonNoIcon);
	result->setClickedCallback(std::move(clicked));
}

void Screen::subtitle(const QString &text) {
	Ui::AddSkip(_list);
	Ui::AddSubsectionTitle(_list, rpl::single(text));
}

void Screen::text(const TextWithEntities &text) {
	Ui::AddSkip(_list);
	const auto label = _list->add(
		object_ptr<Ui::FlatLabel>(_list, rpl::single(text), st::boxLabel),
		st::boxRowPadding);
	label->setSelectable(true);
	Ui::AddSkip(_list);
}

void Screen::note(const QString &text) {
	Ui::AddSkip(_list);
	_list->add(
		object_ptr<Ui::FlatLabel>(
			_list,
			rpl::single(text),
			st::boxDividerLabel),
		st::boxRowPadding);
	Ui::AddSkip(_list);
}

void Screen::separator() {
	Ui::AddSkip(_list);
	Ui::AddDivider(_list);
	Ui::AddSkip(_list);
}

not_null<Screen*> MakeScreen(
		not_null<Ui::GenericBox*> box,
		Screen::Descriptor &&descriptor) {
	const auto result = box->lifetime().make_state<Screen>(
		box,
		std::move(descriptor));
	result->refresh();
	return result;
}

QString Money(float64 value) {
	return QChar(0x20AA) + QString::number(value, 'f', 2);
}

} // namespace Program
