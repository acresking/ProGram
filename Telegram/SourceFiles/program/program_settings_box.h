// ProGram's own settings on this computer.
#pragma once

namespace Ui {
class GenericBox;
} // namespace Ui

namespace Window {
class SessionController;
} // namespace Window

namespace Program {

// Without a controller (the design check) only what needs no account.
void SettingsBox(
	not_null<Ui::GenericBox*> box,
	Window::SessionController *controller);

} // namespace Program
