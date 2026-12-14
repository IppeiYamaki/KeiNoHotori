#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace Engine {
    /// @brief GPU のマーカーの区切りの印を、ID3D12GraphicsCommandList::BeginEvent に渡す形（PIX の旧来の blob）で組む部品（8i）。
    /// @note  WinPixEventRuntime の pix3.h の PIXBeginEvent（コマンドリスト版）が GPU 側に積んでいた物と同じ形を、DLL を使わずに組む（8i で
    ///        WinPixEventRuntime を取り込むのをやめた。配る物に、VC++ のランタイムの DLL を読む DLL を入れないため）。PIX の GPU キャプチャ、RenderDoc、
    ///        DRED（パンくずの文脈）が、この形を区切りの名前として読む。CPU 側の記録（PIX の timing capture の CPU の印）は作らない。
    ///        D3D12 の型を含まない（組むのは CPU の仕事だけ。BeginEvent と EndEvent を呼ぶのは GraphicsDevice）。
    namespace GpuMarkerBlob {
        /// @brief BeginEvent の Metadata に渡す値（PIX の WINPIX_EVENT_PIX3BLOB_VERSION。旧来の blob の印）。
        inline constexpr std::uint32_t kMetadata = 2;

        /// @brief 印の入れ物の 8 バイトの数（PIX の PIXEventsGraphicsRecordSpaceQwords）。
        inline constexpr std::size_t kQwordCount = 64;

        /// @brief 印の入れ物（スタックに置き、BeginEvent を呼ぶ間だけ使う。D3D12 のランタイムは、呼ばれた時点で中身を写す）。
        using Buffer = std::array<std::uint64_t, kQwordCount>;

        /// @brief 区切りの始まりの印を組み、BeginEvent に渡すバイト数を返す。
        /// @param buffer 組む先（返すバイト数の分と、その次の 8 バイト（終わりの 0）を書く。ほかは書かない）
        /// @param name   区切りの名前（0 終端。借用。nullptr は、文字列の無い引数として組む）。入れ物に入らない長い名前は、入る所までにする
        ///               （8 バイトの数で 62 まで。そのときは名前の終わりの 0 を積まない）
        /// @return 印のバイト数（8 の倍数。終わりの 0 の 8 バイトは数えない）
        /// @note  中身は 8 バイトの並びで、[種類（引数のある BeginEvent）、色（0 = PIX が選ぶ）、書式の文字列 L"%s"、名前の文字列]。文字列は、頭の 8 バイト
        ///        （字の写しの単位 8 バイト、広い字）と、UTF-16 の字を 4 つずつ詰めた 8 バイトの並びで、0 の字で終わる。名前を書式の文字列にしないので、
        ///        名前に % があってもそのまま出る。
        [[nodiscard]] std::uint32_t EncodeBeginEvent(Buffer& buffer, const wchar_t* name);
    } // namespace GpuMarkerBlob
} // namespace Engine
