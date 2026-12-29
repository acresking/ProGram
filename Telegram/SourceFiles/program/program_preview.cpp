#include "program/program_preview.h"

#include "base/timer.h"
#include "core/application.h"
#include "logs.h"
#include "mainwindow.h"
#include "program/program_perks_box.h"
#include "program/program_prices_box.h"
#include "program/program_settings_box.h"
#include "program/program_ui.h"
#include "ui/layers/generic_box.h"
#include "window/themes/window_theme.h"
#include "window/window_controller.h"

#include <QtCore/QDir>

namespace Program {
namespace {

struct Step {
	Fn<void()> action;
	QString picture;
	crl::time wait = 2000;
};

struct State {
	std::vector<Step> steps;
	base::Timer timer;
	int index = 0;
};

} // namespace

void StartPreview(rpl::lifetime &lifetime) {
	const auto folder = qEnvironmentVariable("PROGRAM_PREVIEW_DIR");
	if (folder.isEmpty()) {
		return;
	}
	QDir().mkpath(folder);
	const auto state = lifetime.make_state<State>();
	const auto window = [] {
		return Core::App().activePrimaryWindow();
	};
	const auto add = [=](Fn<void()> action, QString picture, crl::time wait) {
		state->steps.push_back({ std::move(action), picture, wait });
	};
	const auto show = [=](int tab, const QString &query) {
		return [=] {
			if (const auto screen = Screen::Last()) {
				screen->show(tab, query);
			}
		};
	};
	const auto click = [=](int index) {
		return [=] {
			if (const auto screen = Screen::Last()) {
				screen->click(index);
			}
		};
	};
	const auto pictures = [=](const QString &suffix) {
		add([=] {
			window()->show(Box(PerksBox), Ui::LayerOption::CloseOther);
		}, u"perks-start"_q + suffix, 9000);
		add(show(1, QString()), u"perks-all"_q + suffix, 2000);
		add(click(0), u"perks-category"_q + suffix, 2000);
		add(click(3), u"perks-benefit"_q + suffix, 2000);
		add(show(3, QString()), u"perks-clubs"_q + suffix, 2000);
		add([=] {
			window()->show(Box(PricesBox), Ui::LayerOption::CloseOther);
		}, u"prices-start"_q + suffix, 25000);
		add(show(0, u"חלב תנובה"_q), u"prices-search"_q + suffix, 3000);
		add(click(0), u"prices-product"_q + suffix, 2000);
		add(show(1, QString()), u"prices-promos"_q + suffix, 2000);
		add(show(2, QString()), u"prices-basket"_q + suffix, 2000);
		add(show(3, QString()), u"prices-branches"_q + suffix, 2000);
		add([=] {
			window()->show(
				Box(SettingsBox, (Window::SessionController*)nullptr),
				Ui::LayerOption::CloseOther);
		}, u"settings"_q + suffix, 2000);
	};
	pictures(u"-1"_q);
	add([] { Window::Theme::ToggleNightMode(); }, QString(), 3000);
	pictures(u"-2"_q);

	state->timer.setCallback([=] {
		if (!window()) {
			state->timer.callOnce(1000);
			return;
		}
		if (state->index > 0) {
			const auto &done = state->steps[state->index - 1];
			if (!done.picture.isEmpty()) {
				window()->widget()->grab().save(
					folder + '/' + done.picture + u".png"_q);
			}
		}
		if (state->index == int(state->steps.size())) {
			LOG(("ProGram Preview: done."));
			Core::Quit();
			return;
		}
		const auto &step = state->steps[state->index++];
		step.action();
		state->timer.callOnce(step.wait);
	});
	state->timer.callOnce(6000);
}

} // namespace Program
