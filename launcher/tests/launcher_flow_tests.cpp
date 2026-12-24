#include "launcher/core/flow/launcher_flow.h"
#include <cassert>
int main() {
    using namespace pal4::launcher;
    Flow f;
    assert(!f.BeginDownload() && !f.ShowUpdateDetails());
    assert(f.BeginCheck() && f.BeginImport(true));
    assert(!f.FinishCheck({"old", "", 1}, true) && f.FinishImport());
    assert(f.BeginCheck());
    assert(f.FinishCheck({"1.2", "说明", 100}, true));
    assert(!f.BeginDownload() && f.ShowUpdateDetails());
    assert(!f.BeginImport(false) && f.BeginDownload());
    assert(!f.BeginCheck() && f.ReportProgress(130, 100));
    assert(f.State().done == 100 && f.FinishDownload());
    assert(f.State().phase == Phase::ReadyToInstall && !f.BeginImport(false));
    assert(f.CancelInstall() && f.BeginImport(true));
    assert(f.State().includeSaves && !f.BeginCheck());
    assert(f.FinishImport("导入失败") && f.State().message == "导入失败");
    assert(f.BeginCheck() && f.FinishCheck({}, false));
    assert(!f.State().available && !f.ShowUpdateDetails());
}
