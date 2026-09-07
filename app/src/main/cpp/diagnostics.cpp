#include <jni.h>
#include <sys/utsname.h>
#include <unistd.h>
#include <string>
extern "C" JNIEXPORT jstring JNICALL
Java_it_archdroid_diagnostics_MainActivity_nativeReport(JNIEnv* env, jclass) {
    utsname info{};
    if (uname(&info) != 0) return env->NewStringUTF("NDK_ERROR uname failed");
    std::string result = std::string("NDK_OK arch=") + info.machine + " kernel=" + info.release
        + " pageSize=" + std::to_string(sysconf(_SC_PAGESIZE))
        + " uid=" + std::to_string(getuid());
    return env->NewStringUTF(result.c_str());
}
