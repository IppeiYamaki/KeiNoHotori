#pragma once

// 事前コンパイルするヘッダー（PCH。エンジン化の E0 ⑤）。Directory.Build.props が、私たちの .cpp（Source/ThirdParty の外）に強制の include（/FI）と /Yu で入れる。
// .cpp は書き換えない（各 .cpp は今までどおり、使うヘッダーを自分で include する。PCH を切ったビルド（/p:FrameworkUsePch=false）でも通るように）。
// 入れるのは、どの層から include してよい物だけ（C++ の標準ライブラリ）。<Windows.h>、D3D12 と DXGI、DirectXMath は入れない
// （全部の .cpp に見えると、層の決まり（FW12-ARC-001・002、ADR-0003）を破っても気付けなくなるため）。
// 選び方: Source/Engine・Source/Game・External/Hub で 8 回以上 include されている標準ヘッダー（2026-11-17 に数えた）。
// ここを直すと、私たちの .cpp が全部コンパイルし直しになる。

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <format>
#include <functional>
#include <initializer_list>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>
