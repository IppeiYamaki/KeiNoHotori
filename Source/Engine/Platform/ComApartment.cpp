#include "Engine/Platform/ComApartment.h"

#include <format>

#include <objbase.h>

#include "Engine/Utility/Logger.h"

namespace Engine {
    ComApartment::~ComApartment() { Finalize(); }

    bool ComApartment::Initialize(ComApartmentKind kind) {
        if (m_isInitialized) {
            return true;
        }
        const bool isMultiThreaded = kind == ComApartmentKind::MultiThreaded;
        const HRESULT result = ::CoInitializeEx(nullptr, isMultiThreaded ? COINIT_MULTITHREADED : COINIT_APARTMENTTHREADED);
        if (result == RPC_E_CHANGED_MODE) {
            // 別の種類で初期化済み。そのまま使い、終えるのはそれを初期化した側に任せる（CoUninitialize を呼ばない）
            ENGINE_LOG_INFO(isMultiThreaded ? "COM is already initialized as a single-threaded apartment on this thread; using it."
                                            : "COM is already initialized as a multithreaded apartment on this thread; using it.");
            m_isInitialized = true;
            m_shouldUninitialize = false;
            return true;
        }
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: CoInitializeEx (hr=0x{:08X}).", static_cast<unsigned int>(result)));
            return false;
        }
        // S_OK も S_FALSE（同じ種類で初期化済み）も、成功した呼び出しごとに CoUninitialize を 1 回呼ぶ
        m_isInitialized = true;
        m_shouldUninitialize = true;
        return true;
    }

    void ComApartment::Finalize() {
        if (m_shouldUninitialize) {
            ::CoUninitialize();
        }
        m_shouldUninitialize = false;
        m_isInitialized = false;
    }
} // namespace Engine
