#pragma once

#include "Engine/Utility/Logger.h"

// アサートを有効にするかを決める唯一の場所。_DEBUG を見るのはここだけにする（CPP-ERR-005、FW12-DBG-001）。
// 最適化ありでデバッグ機能を使う構成（ENGINE_DEBUG_TOOLS）でも有効にする。
#if defined(_DEBUG) || defined(ENGINE_DEBUG_TOOLS)
#define ENGINE_ASSERT_ENABLED 1
#else
#define ENGINE_ASSERT_ENABLED 0
#endif

#if ENGINE_ASSERT_ENABLED
/// @brief 前提が破れたら、ログを残してデバッガーで止める。
#define ENGINE_ASSERT(condition, message) \
    do { \
        if (!(condition)) { \
            ENGINE_LOG_ERROR(message); \
            __debugbreak(); \
        } \
    } while (false)
#else
#define ENGINE_ASSERT(condition, message) ((void)0)
#endif
