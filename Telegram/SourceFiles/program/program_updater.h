// Updates from ProGram's own channel: finds this system's file, downloads
// it, checks ProGram's signature and replaces the program on restart.
#pragma once

namespace Main {
class Domain;
} // namespace Main

namespace Program {

enum class UpdateState {
	None,
	Checking,
	Downloading,
	Ready,
	Failed,
};

struct UpdateStatus {
	UpdateState state = UpdateState::None;
	QString version;
	int percent = 0;

	friend inline bool operator==(
		const UpdateStatus &,
		const UpdateStatus &) = default;
};

void StartUpdater(not_null<Main::Domain*> domain, rpl::lifetime &lifetime);
[[nodiscard]] rpl::producer<QString> UpdateMenuText();

// Restarts into a ready update, otherwise checks the channel again.
void UpdateMenuClicked();

} // namespace Program
