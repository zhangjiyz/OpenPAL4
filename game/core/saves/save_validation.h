#pragma once
#include <stdexcept>
#include <string>

namespace pal4::portable {
// A failed invariant is evidence about the data, not its origin. Keep the
// diagnostic for the log separate from the text presented to the player.
enum class SaveIssue { attributes, identity, level, model, equipment };
struct SaveValidationError final : std::runtime_error {
    SaveIssue issue;
    SaveValidationError(SaveIssue value,const char* detail)
        : std::runtime_error(std::string("invalid save data: ")+detail), issue(value) {}
};
}
