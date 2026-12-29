// Search of music and videos in all of the user's chats, in the order of
// the user's own priorities for channels and groups.
#pragma once

namespace Ui {
class GenericBox;
} // namespace Ui

namespace Window {
class SessionController;
} // namespace Window

namespace Program {

void MediaBox(
	not_null<Ui::GenericBox*> box,
	not_null<Window::SessionController*> controller);

} // namespace Program
