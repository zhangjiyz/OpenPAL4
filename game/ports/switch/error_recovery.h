#pragma once
#include "recovery_record.h"
namespace pal4::dev {
// Only the standalone development probe pre-arms return to Dev Launcher.
// The integrated launcher shares the player NRO and must not reload on exit.
void InitializeErrorRecovery(const char* version,bool armDevLauncher=true) noexcept;
bool ErrorRecoveryAvailable() noexcept;
void SetRecoveryArtifact(int argc,char** argv) noexcept;
void ShutdownErrorRecovery() noexcept;
// Fatal paths skip game/SDL C++ destruction, which may itself be the failure.
// The loader receives success; the actual failure remains in recovery_path.
[[noreturn]] void ExitAfterError(RecoveryKind,const char* message) noexcept;
}
