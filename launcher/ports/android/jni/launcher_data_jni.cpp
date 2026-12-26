#include "launcher/core/import/data_import.h"

#include <jni.h>
#include <stdexcept>
#include <streambuf>
#include <vector>

namespace {
using namespace pal4::launcher;
namespace fs = std::filesystem;

// All callbacks run synchronously on the calling Java worker. Preserve the
// original Java throwable and unwind C++ stage/transaction guards before return.
struct JavaPending {};
void CheckJava(JNIEnv *env) {
    if (env->ExceptionCheck())
        throw JavaPending{};
}

jbyteArray Bytes(JNIEnv *env, std::string_view bytes) {
    auto array = env->NewByteArray(static_cast<jsize>(bytes.size()));
    CheckJava(env);
    if (!bytes.empty()) {
        env->SetByteArrayRegion(array, 0, static_cast<jsize>(bytes.size()),
                                reinterpret_cast<const jbyte *>(bytes.data()));
        CheckJava(env);
    }
    return array;
}
std::string Text(JNIEnv *env, jbyteArray array) {
    if (!array)
        throw std::runtime_error("缺少文件路径");
    const auto size = env->GetArrayLength(array);
    CheckJava(env);
    std::string result(static_cast<std::size_t>(size), '\0');
    if (size) {
        env->GetByteArrayRegion(array, 0, size, reinterpret_cast<jbyte *>(result.data()));
        CheckJava(env);
    }
    return result;
}
jbyteArray PathBytes(JNIEnv *env, const fs::path &path) {
    const auto utf8 = path.u8string();
    return Bytes(env, {reinterpret_cast<const char *>(utf8.data()), utf8.size()});
}

void Report(JNIEnv *env, jclass type, const char *message) noexcept {
    if (env->ExceptionCheck())
        return;
    try {
        const auto fail = env->GetStaticMethodID(type, "fail", "([B)V");
        CheckJava(env);
        env->CallStaticVoidMethod(type, fail, Bytes(env, message));
    } catch (const JavaPending &) {
    } // VM already holds the exception
}

DataLocations Locations(JNIEnv *env, jclass type, jbyteArray directory) {
    const auto raw = Text(env, directory);
    const fs::path root(std::u8string_view(reinterpret_cast<const char8_t *>(raw.data()), raw.size()));
    const auto fold = env->GetStaticMethodID(type, "pathKey", "([BZ)[B");
    CheckJava(env);
    const auto move = env->GetStaticMethodID(type, "publish", "([B[B)V");
    CheckJava(env);
    DataLocations where{root, root / "save"};
    where.pathKey = [=](std::string_view name, bool fromDisk) {
        const auto input = Bytes(env, name);
        const auto output =
            static_cast<jbyteArray>(env->CallStaticObjectMethod(type, fold, input, jboolean(fromDisk)));
        CheckJava(env);
        auto key = Text(env, output);
        env->DeleteLocalRef(input);
        env->DeleteLocalRef(output);
        return key;
    };
    where.publish = [=](const fs::path &staged, const fs::path &destination) {
        const auto source = PathBytes(env, staged);
        const auto target = PathBytes(env, destination);
        env->CallStaticVoidMethod(type, move, source, target);
        CheckJava(env);
        env->DeleteLocalRef(source);
        env->DeleteLocalRef(target);
    };
    return where;
}

// ContentResolver may return a pipe. Read with one reusable Java array and
// accept short positive reads; never call available(), seek, or materialize ZIP.
class ContentBuffer final : public std::streambuf {
    JNIEnv *env;
    jobject stream;
    jmethodID read;
    jbyteArray array;
    std::vector<char> buffer;

  public:
    ContentBuffer(JNIEnv *jni, jobject input) : env(jni), stream(input), buffer(256 * 1024) {
        if (!stream)
            throw std::runtime_error("无法打开所选文件");
        const auto type = env->GetObjectClass(stream);
        CheckJava(env);
        read = env->GetMethodID(type, "read", "([BII)I");
        CheckJava(env);
        array = env->NewByteArray(static_cast<jsize>(buffer.size()));
        CheckJava(env);
    }

  private:
    int_type underflow() override {
        const auto size = static_cast<jint>(buffer.size());
        const auto count = env->CallIntMethod(stream, read, array, 0, size);
        CheckJava(env);
        if (count == -1)
            return traits_type::eof();
        if (count <= 0 || count > size)
            throw std::runtime_error("数据流读取大小无效");
        env->GetByteArrayRegion(array, 0, count, reinterpret_cast<jbyte *>(buffer.data()));
        CheckJava(env);
        setg(buffer.data(), buffer.data(), buffer.data() + count);
        return traits_type::to_int_type(*gptr());
    }
};
} // namespace

extern "C" JNIEXPORT jbyteArray JNICALL Java_org_pal4_port_UserDataPackage_nativeReadinessError(
    JNIEnv *env, jclass type, jbyteArray directory) {
    try {
        return Bytes(env, DataReadinessError(Locations(env, type, directory)));
    } catch (const JavaPending &) {
    } catch (const std::exception &error) {
        Report(env, type, error.what());
    } catch (...) {
        Report(env, type, "检查游戏资源失败");
    }
    return nullptr;
}

extern "C" JNIEXPORT jintArray JNICALL Java_org_pal4_port_UserDataPackage_nativeInstall(
    JNIEnv *env, jclass type, jbyteArray directory, jobject input, jboolean savesOnly,
    jboolean importOrOverwrite, jobject progress, jbyteArray treeStage) {
    try {
        auto where = Locations(env, type, directory);
        if (treeStage && !savesOnly) {
            const auto path = Text(env, treeStage);
            where.treeStage = fs::path(std::u8string_view(reinterpret_cast<const char8_t *>(path.data()), path.size()));
        }
        ContentBuffer source(env, input);
        std::istream stream(&source);
        stream.exceptions(std::ios::badbit);
        DataProgress callback;
        if (progress) {
            const auto progressClass = env->GetObjectClass(progress);
            CheckJava(env);
            const auto update = env->GetMethodID(progressClass, "update", "(JJ)V");
            CheckJava(env);
            const auto publishing = env->GetMethodID(progressClass, "publishing", "(II)V");
            CheckJava(env);
            where.publishing = [=](std::size_t done, std::size_t total) {
                env->CallVoidMethod(progress, publishing, static_cast<jint>(done), static_cast<jint>(total));
                CheckJava(env);
            };
            callback = [=](std::uint64_t done, std::uint64_t total) {
                env->CallVoidMethod(progress, update, static_cast<jlong>(done), static_cast<jlong>(total));
                CheckJava(env);
                return true;
            };
        }
        auto result = env->NewIntArray(2);
        CheckJava(env);
        const auto imported = savesOnly == JNI_TRUE
                                  ? ImportSavePackage(where, stream, importOrOverwrite == JNI_TRUE, callback)
                                  : ImportDataPackage(where, stream, importOrOverwrite == JNI_TRUE, callback);
        const jint values[]{static_cast<jint>(imported.savedSlots), static_cast<jint>(imported.skippedSlots)};
        env->SetIntArrayRegion(result, 0, 2, values);
        CheckJava(env);
        return result;
    } catch (const JavaPending &) {
    } catch (const std::exception &error) {
        Report(env, type, error.what());
    } catch (...) {
        Report(env, type, "数据导入失败");
    }
    return nullptr;
}
