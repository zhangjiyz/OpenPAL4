#include "launcher/core/update/update_manifest.h"
#include <jni.h>
#include <array>
#include <exception>
#include <stdexcept>
#include <string>

extern "C" JNIEXPORT jobjectArray JNICALL
Java_org_pal4_port_AndroidUpdateClient_00024NativeManifest_parse(JNIEnv *env, jclass, jbyteArray input) {
    try {
        if (!input)
            throw std::invalid_argument("missing manifest");
        const auto length = env->GetArrayLength(input);
        if (length < 0 || length > 4096)
            throw std::invalid_argument("manifest length");
        std::string json(static_cast<std::size_t>(length), '\0');
        if (length)
            env->GetByteArrayRegion(input, 0, length, reinterpret_cast<jbyte *>(json.data()));
        if (env->ExceptionCheck())
            return nullptr;
#ifdef PAL4_ANDROID_DUAL_SCREEN
        constexpr auto platform = pal4::launcher::Platform::android_ds;
#else
        constexpr auto platform = pal4::launcher::Platform::android;
#endif
        const auto m = pal4::launcher::ParseManifest(json, platform);
        const std::array<std::string, 8> values{std::to_string(m.versionCode),
                                                m.version,
                                                m.file,
                                                std::to_string(m.size),
                                                m.tag,
                                                m.sha256,
                                                m.releaseNotes,
                                                m.coreVersion};
        jclass byte_array = env->FindClass("[B");
        if (!byte_array)
            return nullptr;
        jobjectArray result = env->NewObjectArray(static_cast<jsize>(values.size()), byte_array, nullptr);
        env->DeleteLocalRef(byte_array);
        if (!result)
            return nullptr;
        for (jsize i = 0; i < static_cast<jsize>(values.size()); ++i) {
            const auto &value = values[static_cast<std::size_t>(i)];
            jbyteArray field = env->NewByteArray(static_cast<jsize>(value.size()));
            if (!field)
                return nullptr;
            if (!value.empty())
                env->SetByteArrayRegion(field, 0, static_cast<jsize>(value.size()),
                                        reinterpret_cast<const jbyte *>(value.data()));
            if (env->ExceptionCheck()) {
                env->DeleteLocalRef(field);
                return nullptr;
            }
            env->SetObjectArrayElement(result, i, field);
            env->DeleteLocalRef(field);
            if (env->ExceptionCheck())
                return nullptr;
        }
        return result;
    } catch (const std::exception &) {
        jclass exception = env->FindClass("java/io/IOException");
        if (exception)
            env->ThrowNew(exception, "Invalid Android update manifest");
        return nullptr;
    }
}
