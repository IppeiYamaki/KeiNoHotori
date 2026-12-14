#include "Engine/Platform/CrashLog.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>

#include <Windows.h>

#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        /// 落ちたスレッドのスタックに残す大きさ（スタックの溢れのとき、フィルターと 1 行の書き込みが使う分。SetThreadStackGuarantee）
        constexpr unsigned long kStackGuaranteeBytes = 32u * 1024u;

        /// InstallCrashLog を呼んだか（InstallCrashLogForCurrentThread が見る）
        std::atomic<bool> s_isInstalled = false;

        /// @brief 落ちた所のモジュールのファイルの名前（パスは外す。UTF-8）と、モジュールの頭からのオフセットを求める（ヒープを使わない）。
        /// @return モジュールの名前が分かれば true（false なら outOffset は番地そのもの）
        [[nodiscard]] bool DescribeAddress(const void* address, char* outModuleName, std::size_t moduleNameSize, std::uintptr_t& outOffset) {
            std::snprintf(outModuleName, moduleNameSize, "unknown");
            outOffset = reinterpret_cast<std::uintptr_t>(address);
            HMODULE module = nullptr;
            if (address == nullptr ||
                ::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCWSTR>(address), &module) == FALSE) {
                return false;
            }
            wchar_t path[MAX_PATH] = {};
            const DWORD length = ::GetModuleFileNameW(module, path, MAX_PATH);
            if (length == 0 || length >= MAX_PATH) {
                return false; // 名前が分からないときは、オフセットでなく番地のまま出す（どのモジュールの頭からかが分からないので）
            }
            outOffset = reinterpret_cast<std::uintptr_t>(address) - reinterpret_cast<std::uintptr_t>(module);
            const wchar_t* fileName = path;
            for (const wchar_t* cursor = path; *cursor != L'\0'; ++cursor) {
                if (*cursor == L'\\' || *cursor == L'/') {
                    fileName = cursor + 1;
                }
            }
            // StringConvert の WideToUtf8 はヒープを使うので、固定の長さの列へ直に直す（落ちた所のヒープは壊れているかもしれない）
            if (::WideCharToMultiByte(CP_UTF8, 0, fileName, -1, outModuleName, static_cast<int>(moduleNameSize), nullptr, nullptr) == 0) {
                std::snprintf(outModuleName, moduleNameSize, "unknown");
                outOffset = reinterpret_cast<std::uintptr_t>(address);
                return false;
            }
            return true;
        }

        /// @brief 捕まえられなかった例外（デバッガーの下では呼ばれない）。1 行を書いて、Windows の既定の扱いへ渡す。
        LONG WINAPI OnUnhandledException(EXCEPTION_POINTERS* pointers) {
            const EXCEPTION_RECORD* record = pointers != nullptr ? pointers->ExceptionRecord : nullptr;
            const DWORD code = record != nullptr ? record->ExceptionCode : 0;
            char moduleName[MAX_PATH] = {};
            std::uintptr_t offset = 0;
            const bool hasModule = DescribeAddress(record != nullptr ? record->ExceptionAddress : nullptr, moduleName, sizeof(moduleName), offset);
            char message[512] = {};
            if (hasModule) {
                std::snprintf(message, sizeof(message), "crashed (exception 0x%08lX at %s+0x%llX). The process ends.", static_cast<unsigned long>(code), moduleName,
                    static_cast<unsigned long long>(offset));
            }
            else {
                std::snprintf(message, sizeof(message), "crashed (exception 0x%08lX at 0x%llX in an unknown module). The process ends.", static_cast<unsigned long>(code),
                    static_cast<unsigned long long>(offset));
            }
            Logger::WriteCrashLine("Engine::CrashLog", message);
            return EXCEPTION_CONTINUE_SEARCH;
        }

        /// @brief std::terminate（noexcept の関数から例外が出たときなど）。1 行を書いて終える。
        [[noreturn]] void OnTerminate() {
            Logger::WriteCrashLine("Engine::CrashLog", "terminated (std::terminate was called). The process ends.");
            std::abort();
        }

        /// @brief 純粋仮想関数の呼び出し（壊れた物や、作りかけの物の仮想関数）。1 行を書いて終える（既定の扱いも終えるので、終え方は変わらない）。
        [[noreturn]] void OnPureCall() {
            Logger::WriteCrashLine("Engine::CrashLog", "terminated (a pure virtual function was called). The process ends.");
            std::abort();
        }

        /// @brief C ランタイムの関数に不正な引数を渡した（範囲の外の番号の書式など）。1 行を書いて終える（既定の扱いも終えるので、終え方は変わらない。
        ///        戻ると、呼んだ関数が誤りの値を返して続いてしまうので、戻らない）。
        [[noreturn]] void OnInvalidParameter(const wchar_t*, const wchar_t*, const wchar_t*, unsigned int, std::uintptr_t) {
            Logger::WriteCrashLine("Engine::CrashLog", "terminated (an invalid parameter was passed to a C runtime function). The process ends.");
            std::abort();
        }

        /// @brief 今のスレッドの std::terminate の口とスタックの保証を置く。
        void InstallForThread() {
            (void)std::set_terminate(&OnTerminate);
            ULONG guarantee = kStackGuaranteeBytes;
            (void)::SetThreadStackGuarantee(&guarantee);
        }
    } // namespace

    void InstallCrashLog() {
        (void)::SetUnhandledExceptionFilter(&OnUnhandledException);
        (void)_set_purecall_handler(&OnPureCall);
        (void)_set_invalid_parameter_handler(&OnInvalidParameter);
        InstallForThread();
        s_isInstalled.store(true, std::memory_order_release);
    }

    void InstallCrashLogForCurrentThread() {
        if (s_isInstalled.load(std::memory_order_acquire)) {
            InstallForThread();
        }
    }
} // namespace Engine
