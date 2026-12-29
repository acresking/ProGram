// The design check: with PROGRAM_PREVIEW_DIR set, saves pictures of
// ProGram's windows to that folder and quits. Does nothing otherwise.
#pragma once

namespace Program {

void StartPreview(rpl::lifetime &lifetime);

} // namespace Program
