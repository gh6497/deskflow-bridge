/* JNI wrapper for the shared C bridge engine.
 * SPDX-License-Identifier: Apache-2.0 */
#include <jni.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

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
    jint width, jint height, jint mouse_mode, jint android_api)
{
    (void)clazz;
    char *host_copy = copy_string(env, host);
    char *name_copy = copy_string(env, name);
    struct otg_android_engine *engine = otg_android_engine_start(
        host_copy, (uint16_t)port, name_copy, width, height, mouse_mode, android_api);
    free(host_copy);
    free(name_copy);
    return (jlong)(intptr_t)engine;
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
