# The portable core (../../../../../core) and the shared session, plus the JNI layer.
LOCAL_PATH := $(call my-dir)
CORE := $(LOCAL_PATH)/../../../../../core
include $(CLEAR_VARS)
LOCAL_MODULE := mtsemu
LOCAL_ARM_MODE := arm
LOCAL_C_INCLUDES := $(CORE)
LOCAL_SRC_FILES := mtsjni.cpp $(CORE)/session.cpp $(addprefix $(CORE)/,sh4.c mach.c coral.c dev.c)
LOCAL_CFLAGS := -O3 -std=c11 -Wall -Wno-unused-function -fvisibility=hidden
LOCAL_CPPFLAGS := -O3 -std=c++17 -fexceptions -Wall -fvisibility=hidden
LOCAL_LDLIBS := -llog -laaudio -lm
include $(BUILD_SHARED_LIBRARY)
