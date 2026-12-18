#include <jni.h>
#include <dlfcn.h>
#include <android/log.h>
#include <string.h>
#include <stdio.h>

#define TAG "OpenXRayPreload"

JNIEXPORT jboolean JNICALL
Java_org_openxray_XRayActivity_nativePreloadGlobal(
    JNIEnv* env, jclass clazz, jstring jLibDir, jobjectArray jLibs)
{
    (void)clazz;
    const char* libDir = (*env)->GetStringUTFChars(env, jLibDir, NULL);
    if (!libDir) return JNI_FALSE;

    jsize count = (*env)->GetArrayLength(env, jLibs);
    jboolean ok = JNI_TRUE;
    for (jsize i = 0; i < count; ++i) {
        jstring jName = (jstring)(*env)->GetObjectArrayElement(env, jLibs, i);
        const char* name = (*env)->GetStringUTFChars(env, jName, NULL);
        char path[1024];
        snprintf(path, sizeof(path), "%s/lib%s.so", libDir, name);
        void* h = dlopen(path, RTLD_NOW | RTLD_GLOBAL);
        if (!h) {
            __android_log_print(ANDROID_LOG_ERROR, TAG, "dlopen(GLOBAL) failed for %s: %s", path, dlerror());
            ok = JNI_FALSE;
        } else {
            __android_log_print(ANDROID_LOG_INFO, TAG, "dlopen(GLOBAL) ok: %s", name);
        }
        (*env)->ReleaseStringUTFChars(env, jName, name);
        (*env)->DeleteLocalRef(env, jName);
    }

    (*env)->ReleaseStringUTFChars(env, jLibDir, libDir);
    return ok;
}
