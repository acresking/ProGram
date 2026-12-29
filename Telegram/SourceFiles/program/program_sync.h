// Brings what was chosen on the phone (clubs, basket, branches, saved
// benefits, the word filter, channel priorities) from its backup in the
// private group. Nothing is written to the group from here.
#pragma once

#include <QtCore/QJsonObject>

namespace Main {
class Domain;
class Session;
} // namespace Main

namespace Program {

[[nodiscard]] bool SyncAvailable();
void StartSync(not_null<Main::Domain*> domain, rpl::lifetime &lifetime);
void SyncNow();
[[nodiscard]] QString SyncText();
[[nodiscard]] rpl::producer<> SyncChanges();

// A settings or a backup file (".program") chosen by the user.
// Returns an error text, empty when all is well.
[[nodiscard]] QString ImportFile(const QByteArray &data, uint64 userId);

} // namespace Program
