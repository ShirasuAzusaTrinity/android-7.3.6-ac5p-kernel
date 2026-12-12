#ifndef AC5P_LOG_LOG_H
#define AC5P_LOG_LOG_H
#include <android/log.h>
#define ALOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)
#endif
