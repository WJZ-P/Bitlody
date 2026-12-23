#pragma once
// The number of this process, for people who look for it in the task manager.

namespace bitlody::server {
int processId() noexcept;
}
