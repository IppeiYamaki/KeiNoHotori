#include "Engine/Graphics/Animation/ModelPhysicsRuntime.h"

#include <array>
#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <format>
#include <utility>

#include "Engine/Utility/Logger.h"

// Jolt のほかのヘッダーは Jolt.h の定義を前提にするので、Jolt.h を先に置く（Jolt を include するのは、この .cpp と ModelPhysicsWorld.cpp だけ）
#include "ThirdParty/JoltPhysics/Jolt/Jolt.h"

#include "ThirdParty/JoltPhysics/Jolt/Core/Factory.h"
#include "ThirdParty/JoltPhysics/Jolt/RegisterTypes.h"

namespace Engine {
    namespace {
        /// @brief Jolt の Trace の 1 行を書く場所の大きさ（バイト。超えた分は切る）。
        constexpr std::size_t kTraceBufferSize = 1024;
    } // namespace

    struct ModelPhysicsRuntime::Impl {
        /// @brief Jolt の Trace（printf の形の 1 行）を Warn にする（Jolt は、容量が足りないときなどに Trace で知らせる）。
        static void TraceToLogger(const char* format, ...);

#if defined(JPH_ENABLE_ASSERTS)
        /// @brief Jolt の中のアサートを Error にする。止めない（false を返すと、Jolt はブレークポイントで止めずに続ける）。
        static bool AssertFailedToLogger(const char* expression, const char* message, const char* file, JPH::uint line);
#endif

        std::unique_ptr<JPH::Factory> m_factory;      ///< Jolt の型の表（Factory::sInstance に貸す。Jolt の物は Jolt の割り当てで new と delete をする）
        JPH::TraceFunction m_previousTrace = nullptr; ///< Initialize の前の Trace（Finalize で戻す）
#if defined(JPH_ENABLE_ASSERTS)
        JPH::AssertFailedFunction m_previousAssertFailed = nullptr; ///< Initialize の前の AssertFailed（Finalize で戻す）
#endif
    };

    void ModelPhysicsRuntime::Impl::TraceToLogger(const char* format, ...) {
        std::array<char, kTraceBufferSize> text = {};
        va_list arguments;
        va_start(arguments, format);
        std::vsnprintf(text.data(), text.size(), format, arguments);
        va_end(arguments);
        ENGINE_LOG_WARN(std::format("Jolt Physics: {}", text.data()));
    }

#if defined(JPH_ENABLE_ASSERTS)
    bool ModelPhysicsRuntime::Impl::AssertFailedToLogger(const char* expression, const char* message, const char* file, JPH::uint line) {
        ENGINE_LOG_ERROR(std::format("failed: Jolt Physics assert ({}){}{} at {}({}).", expression, message != nullptr ? ": " : "", message != nullptr ? message : "", file, line));
        return false;
    }
#endif

    ModelPhysicsRuntime::ModelPhysicsRuntime() = default;

    ModelPhysicsRuntime::~ModelPhysicsRuntime() { Finalize(); }

    bool ModelPhysicsRuntime::Initialize() {
        if (m_impl != nullptr) {
            return true;
        }
        // 版と JPH_ の定義（型の形を変える）が、Jolt の .cpp と同じか（定義は Directory.Build.props の 1 か所でそろえてある）
        if (!JPH::VerifyJoltVersionID()) {
            ENGINE_LOG_ERROR("failed: the Jolt Physics version or JPH_ defines of this code do not match the Jolt Physics library.");
            return false;
        }
        // Jolt の準備は、Jolt の中の static でプロセスに 1 つ。ほかの物（2 つ目の ModelPhysicsRuntime など）が準備してあれば、触らない
        if (JPH::Factory::sInstance != nullptr) {
            ENGINE_LOG_ERROR("failed: Jolt Physics is already initialized in this process (JPH::Factory::sInstance is set by another owner).");
            return false;
        }
        auto impl = std::make_unique<Impl>();
        // Jolt の物の new と delete が使う割り当て（Jolt の既定の malloc と free）を、ほかの準備より先に登録する
        JPH::RegisterDefaultAllocator();
        impl->m_previousTrace = JPH::Trace;
        JPH::Trace = &Impl::TraceToLogger;
#if defined(JPH_ENABLE_ASSERTS)
        impl->m_previousAssertFailed = JPH::AssertFailed;
        JPH::AssertFailed = &Impl::AssertFailedToLogger;
#endif
        impl->m_factory = std::make_unique<JPH::Factory>();
        JPH::Factory::sInstance = impl->m_factory.get();
        JPH::RegisterTypes();
        m_impl = std::move(impl);
        return true;
    }

    void ModelPhysicsRuntime::Finalize() {
        if (m_impl == nullptr) {
            return;
        }
        // Initialize の逆の順に外す（UnregisterTypes は、型の表を空にし、既定の材質 PhysicsMaterial::sDefault も外す）
        JPH::UnregisterTypes();
        JPH::Factory::sInstance = nullptr;
        m_impl->m_factory.reset();
#if defined(JPH_ENABLE_ASSERTS)
        JPH::AssertFailed = m_impl->m_previousAssertFailed;
#endif
        JPH::Trace = m_impl->m_previousTrace;
        // メモリの割り当ての登録は、Jolt に外す口が無いので残す（Jolt の既定の割り当てのまま）
        m_impl.reset();
    }

    std::string GetJoltPhysicsVersionText() { return std::format("{}.{}.{}", JPH_VERSION_MAJOR, JPH_VERSION_MINOR, JPH_VERSION_PATCH); }
} // namespace Engine
