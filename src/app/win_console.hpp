#pragma once

namespace md {

// The Windows build has no console window of its own. Started from a
// terminal, it writes its messages there instead; elsewhere this does nothing.
void attach_parent_console();

}  // namespace md
