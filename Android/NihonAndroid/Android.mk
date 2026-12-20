LOCAL_PATH := $(call my-dir)

include $(CLEAR_VARS)
LOCAL_MODULE := nihon
LOCAL_SRC_FILES := \
    main.cpp \
    CrashReporter/CrashReporter.cpp \
    Engine/BackendLoader.cpp \
    Engine/Options.cpp \
    Engine/Patchfinder.cpp \
    Engine/Redirection.cpp \
    Engine/Unreal.cpp \
    FortniteGame/Hooks.cpp \
    FortniteGame/Partyhub.cpp

LOCAL_C_INCLUDES := \
    $(LOCAL_PATH) \
    $(LOCAL_PATH)/ThirdParty/dobby

LOCAL_STATIC_LIBRARIES := dobby
LOCAL_CPPFLAGS := -std=c++20 -O2 -fvisibility=hidden -fPIC -Wall -Wextra -Wno-unused-parameter
LOCAL_LDLIBS := -llog -ldl
LOCAL_MODULE_FILENAME := libnihon

include $(BUILD_SHARED_LIBRARY)

include $(CLEAR_VARS)
LOCAL_MODULE := dobby
LOCAL_SRC_FILES := ThirdParty/dobby/libdobby.a
LOCAL_EXPORT_C_INCLUDES := $(LOCAL_PATH)/ThirdParty/dobby
include $(PREBUILT_STATIC_LIBRARY)
