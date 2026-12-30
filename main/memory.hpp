#pragma once
namespace board {
// Lets TLS use PSRAM. Call before the first network access.
void prepareTls();
}
