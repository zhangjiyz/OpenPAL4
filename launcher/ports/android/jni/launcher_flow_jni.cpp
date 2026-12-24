#include "launcher/core/flow/launcher_flow.h"
#include <jni.h>
#include <new>

namespace {
using namespace pal4::launcher;
Flow &flow(jlong handle) {
    return *reinterpret_cast<Flow *>(handle);
}
} // namespace
#define JNI_FLOW(method) JNICALL Java_org_pal4_port_LauncherFlow_##method
extern "C" {
JNIEXPORT jlong JNI_FLOW(create)(JNIEnv *env, jclass) {
    auto *value = new (std::nothrow) Flow;
    if (!value)
        env->ThrowNew(env->FindClass("java/lang/OutOfMemoryError"), "launcher");
    return reinterpret_cast<jlong>(value);
}
JNIEXPORT void JNI_FLOW(destroy)(JNIEnv *, jclass, jlong h) {
    delete &flow(h);
}
JNIEXPORT jboolean JNI_FLOW(checking)(JNIEnv *, jclass, jlong h) {
    return flow(h).State().phase == Phase::Checking;
}
JNIEXPORT jboolean JNI_FLOW(beginCheck)(JNIEnv *, jclass, jlong h) {
    return flow(h).BeginCheck();
}
JNIEXPORT jboolean JNI_FLOW(finishCheck)(JNIEnv *, jclass, jlong h, jboolean ok, jboolean available,
                                         jlong size) {
    // Version/notes already belong to the validated Java UpdateInfo instance.
    return flow(h).FinishCheck({{}, {}, static_cast<std::uint64_t>(size)}, available, ok ? "" : "check");
}
JNIEXPORT jboolean JNI_FLOW(details)(JNIEnv *, jclass, jlong h, jboolean show) {
    if (show)
        return flow(h).ShowUpdateDetails();
    flow(h).DismissDetails();
    return true;
}
JNIEXPORT jboolean JNI_FLOW(download)(JNIEnv *, jclass, jlong h) {
    return flow(h).BeginDownload();
}
JNIEXPORT jboolean JNI_FLOW(finishDownload)(JNIEnv *, jclass, jlong h, jboolean ok) {
    return flow(h).FinishDownload(ok ? "" : "download");
}
JNIEXPORT void JNI_FLOW(endInstall)(JNIEnv *, jclass, jlong h) {
    flow(h).CancelInstall();
}
JNIEXPORT jboolean JNI_FLOW(beginImport)(JNIEnv *, jclass, jlong h, jboolean saves) {
    return flow(h).BeginImport(saves);
}
JNIEXPORT void JNI_FLOW(finishImport)(JNIEnv *, jclass, jlong h, jboolean ok) {
    flow(h).FinishImport(ok ? "" : "import");
}
JNIEXPORT jboolean JNI_FLOW(busy)(JNIEnv *, jclass, jlong h) {
    const auto phase = flow(h).State().phase;
    return phase != Phase::Idle && phase != Phase::Checking;
}
JNIEXPORT jint JNI_FLOW(progress)(JNIEnv *, jclass, jlong h, jlong done, jlong total) {
    if (total <= 0 || !flow(h).ReportProgress(std::max<jlong>(done, 0), total))
        return -1;
    const auto &view = flow(h).State();
    return static_cast<jint>(view.done * 100 / view.total);
}
}
