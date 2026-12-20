#include <jni.h>
#include <string>
#include "../Engine/Options.h"
#include "../Engine/Redirection.h"

namespace
{
    jstring MakeJString(JNIEnv* env, const std::string& str)
    {
        return env->NewStringUTF(str.c_str());
    }

    std::string BuildGraphqlUrl()
    {
        const std::string& base = Nihon::Redirection::BackendBase();
        if (!base.empty())
            return base + "/partyhub/graphql";
        return Nihon::Options::BackendUrl + "/partyhub/graphql";
    }
}

extern "C"
{
    // Native NihonAndroid Partyhub JNI exports
    JNIEXPORT jstring JNICALL Java_com_nihon_android_Partyhub_getLoginUrl(JNIEnv* env, jclass)
    {
        return MakeJString(env, Nihon::Options::LoginUrl);
    }

    JNIEXPORT jstring JNICALL Java_com_nihon_android_Partyhub_getRegisterUrl(JNIEnv* env, jclass)
    {
        return MakeJString(env, Nihon::Options::RegisterUrl);
    }

    JNIEXPORT jstring JNICALL Java_com_nihon_android_Partyhub_getGraphqlUrl(JNIEnv* env, jclass)
    {
        return MakeJString(env, BuildGraphqlUrl());
    }

    // Moonwave-compatible Partyhub JNI aliases (drop-in smali compatibility)
    JNIEXPORT jstring JNICALL Java_com_razer_moonwave_Partyhub_getLoginUrl(JNIEnv* env, jclass)
    {
        return MakeJString(env, Nihon::Options::LoginUrl);
    }

    JNIEXPORT jstring JNICALL Java_com_razer_moonwave_Partyhub_getRegisterUrl(JNIEnv* env, jclass)
    {
        return MakeJString(env, Nihon::Options::RegisterUrl);
    }

    JNIEXPORT jstring JNICALL Java_com_razer_moonwave_Partyhub_getGraphqlUrl(JNIEnv* env, jclass)
    {
        return MakeJString(env, BuildGraphqlUrl());
    }
}
