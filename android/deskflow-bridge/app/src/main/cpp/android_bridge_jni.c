/* JNI wrapper for the shared C bridge engine.
 * SPDX-License-Identifier: Apache-2.0 */
#include <jni.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "android_engine.h"

static char *copy_string(JNIEnv *env, jstring value)
{
    if (!value) return NULL;
    const char *text = (*env)->GetStringUTFChars(env, value, NULL);
    if (!text) return NULL;
    char *copy = strdup(text);
    (*env)->ReleaseStringUTFChars(env, value, text);
    return copy;
}

JNIEXPORT jlong JNICALL
Java_com_github_gh6497_deskflowotg_AndroidBridgeNative_start(
    JNIEnv *env, jclass clazz, jstring host, jint port, jstring name,
    jint width, jint height, jint mouse_mode, jint android_api, jdouble sensitivity,
    jint pointer_speed, jdouble cursor_scale, jboolean clipboard,
    jstring unlock_pin, jint transport_fd)
{
    (void)clazz;
    char *host_copy = copy_string(env, host);
    char *name_copy = copy_string(env, name);
    char *unlock_pin_copy = copy_string(env, unlock_pin);
    struct otg_android_engine *engine = otg_android_engine_start(
        host_copy, (uint16_t)port, name_copy, width, height, mouse_mode, android_api,
        transport_fd, sensitivity, pointer_speed, cursor_scale, clipboard != JNI_FALSE,
        unlock_pin_copy);
    free(host_copy);
    free(name_copy);
    free(unlock_pin_copy);
    return (jlong)(intptr_t)engine;
}

JNIEXPORT void JNICALL
Java_com_github_gh6497_deskflowotg_AndroidBridgeNative_setClipboardEnabled(
    JNIEnv *env, jclass clazz, jlong handle, jboolean enabled)
{
    (void)env;
    (void)clazz;
    otg_android_engine_set_clipboard_enabled(
        (struct otg_android_engine *)(intptr_t)handle, enabled != JNI_FALSE);
}

JNIEXPORT jboolean JNICALL
Java_com_github_gh6497_deskflowotg_AndroidBridgeNative_takeUnlockRequest(
    JNIEnv *env, jclass clazz, jlong handle)
{
    (void)env;
    (void)clazz;
    return otg_android_engine_take_unlock_request(
               (struct otg_android_engine *)(intptr_t)handle) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_com_github_gh6497_deskflowotg_AndroidBridgeNative_setUnlockState(
    JNIEnv *env, jclass clazz, jlong handle, jboolean valid, jboolean locked)
{
    (void)env;
    (void)clazz;
    otg_android_engine_set_unlock_state(
        (struct otg_android_engine *)(intptr_t)handle,
        valid != JNI_FALSE, locked != JNI_FALSE);
}

JNIEXPORT void JNICALL
Java_com_github_gh6497_deskflowotg_AndroidBridgeNative_updateDisplay(
    JNIEnv *env, jclass clazz, jlong handle, jint width, jint height, jint rotation)
{
    (void)env;
    (void)clazz;
    otg_android_engine_update_display((struct otg_android_engine *)(intptr_t)handle,
                                      width, height, rotation);
}

JNIEXPORT void JNICALL
Java_com_github_gh6497_deskflowotg_AndroidBridgeNative_setClipboard(
    JNIEnv *env, jclass clazz, jlong handle, jstring text)
{
    (void)clazz;
    if (!text) return;
    const char *value = (*env)->GetStringUTFChars(env, text, NULL);
    if (!value) return;
    (void)otg_android_engine_set_clipboard(
        (struct otg_android_engine *)(intptr_t)handle, value, strlen(value));
    (*env)->ReleaseStringUTFChars(env, text, value);
}

JNIEXPORT jstring JNICALL
Java_com_github_gh6497_deskflowotg_AndroidBridgeNative_pollClipboard(
    JNIEnv *env, jclass clazz, jlong handle)
{
    (void)clazz;
    char *text = otg_android_engine_take_clipboard(
        (struct otg_android_engine *)(intptr_t)handle);
    if (!text) return NULL;
    jstring result = (*env)->NewStringUTF(env, text);
    free(text);
    return result;
}

JNIEXPORT jint JNICALL
Java_com_github_gh6497_deskflowotg_AndroidBridgeNative_openTls(
    JNIEnv *env, jclass clazz, jstring host, jint port, jstring fingerprint)
{
    (void)clazz;
    int fds[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, fds) != 0) return -1;
    (void)fcntl(fds[0], F_SETFD, FD_CLOEXEC);
    (void)fcntl(fds[1], F_SETFD, FD_CLOEXEC);

    jclass pfdClass = (*env)->FindClass(env, "android/os/ParcelFileDescriptor");
    jmethodID adopt = pfdClass ? (*env)->GetStaticMethodID(
        env, pfdClass, "adoptFd", "(I)Landroid/os/ParcelFileDescriptor;") : NULL;
    jclass proxyClass = (*env)->FindClass(
        env, "com/github/gh6497/deskflowotg/AndroidTlsProxy");
    jmethodID start = proxyClass ? (*env)->GetStaticMethodID(env, proxyClass,
        "start", "(Landroid/os/ParcelFileDescriptor;Ljava/lang/String;ILjava/lang/String;)V") : NULL;
    jstring hostCopy = host ? (jstring)(*env)->NewLocalRef(env, host) : NULL;
    jstring fingerprintCopy = fingerprint ? (jstring)(*env)->NewLocalRef(env, fingerprint) : NULL;
    jobject descriptor = adopt ? (*env)->CallStaticObjectMethod(env, pfdClass, adopt, fds[1]) : NULL;
    if (!descriptor || !start || (*env)->ExceptionCheck(env)) {
        (*env)->ExceptionClear(env);
        close(fds[0]);
        if (!descriptor) close(fds[1]);
        return -1;
    }
    (*env)->CallStaticVoidMethod(env, proxyClass, start, descriptor, hostCopy, port,
                                 fingerprintCopy);
    if ((*env)->ExceptionCheck(env)) {
        (*env)->ExceptionClear(env);
        close(fds[0]);
        return -1;
    }
    return fds[0];
}

JNIEXPORT void JNICALL
Java_com_github_gh6497_deskflowotg_AndroidBridgeNative_stop(
    JNIEnv *env, jclass clazz, jlong handle)
{
    (void)env;
    (void)clazz;
    otg_android_engine_stop((struct otg_android_engine *)(intptr_t)handle);
}

JNIEXPORT jstring JNICALL
Java_com_github_gh6497_deskflowotg_AndroidBridgeNative_status(
    JNIEnv *env, jclass clazz, jlong handle)
{
    (void)clazz;
    return (*env)->NewStringUTF(env, otg_android_engine_status(
        (struct otg_android_engine *)(intptr_t)handle));
}
