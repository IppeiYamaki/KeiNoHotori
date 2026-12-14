#include "Engine/Platform/Audio/MediaFoundationDecoder.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <limits>
#include <string_view>
#include <utility>
#include <vector>

#include <Windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <propidl.h>
#include <shlwapi.h>
#include <wrl/client.h>

#include "Engine/Platform/Audio/Mp3GaplessInfo.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"

// GUID（MF_MT_SUBTYPE など）は静的な mfuuid.lib にある。mfplat.lib と mfreadwrite.lib はリンクしない（DLL は Initialize が手で読む）
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "shlwapi.lib")

namespace Engine {
    /// @brief 手で読んだ DLL と、そこから引いた関数。型は Windows SDK の宣言から取る（宣言を使うだけで、import はしない）。
    struct MediaFoundationDecoder::Binding {
        HMODULE m_platform = nullptr;  ///< mfplat.dll
        HMODULE m_readWrite = nullptr; ///< mfreadwrite.dll
        decltype(&::MFStartup) m_startup = nullptr;
        decltype(&::MFShutdown) m_shutdown = nullptr;
        decltype(&::MFCreateMFByteStreamOnStream) m_createByteStreamOnStream = nullptr;
        decltype(&::MFCreateMediaType) m_createMediaType = nullptr;
        decltype(&::MFCreateSourceReaderFromByteStream) m_createSourceReaderFromByteStream = nullptr;
    };

    namespace {
        using Microsoft::WRL::ComPtr;

        constexpr const wchar_t* kPlatformDllName = L"mfplat.dll";
        constexpr const wchar_t* kReadWriteDllName = L"mfreadwrite.dll";
        constexpr std::uint32_t kBitsPerSample = 16;               ///< 解いて出す PCM のビットの数
        constexpr std::uint64_t kTicksPerSecond = 10'000'000;      ///< Media Foundation の時間の単位（100 ナノ秒）が 1 秒にいくつか
        constexpr std::size_t kReserveInputRatio = 64;             ///< 先に確保する大きさの上限: 入力のバイトの数の何倍までか
        constexpr std::size_t kReserveLimit = 64u * 1024u * 1024u; ///< 先に確保する大きさの上限（バイト）
        constexpr std::uint32_t kMaximumEmptyReadCount = 10000;    ///< 標本も終わりの旗も無い返事が、これだけ続いたら止める（終わらない読みの守り）

        /// @brief DLL から関数を引く。
        /// @return 無ければ false（GetLastError に理由）
        template <typename TFunction>
        [[nodiscard]] bool TryFindFunction(HMODULE module, const char* name, TFunction& outFunction) {
            // GetProcAddress は A 版しか無い。返るのは形の決まっていない関数のポインターなので、API の境界で SDK の宣言の型に替える
            outFunction = reinterpret_cast<TFunction>(reinterpret_cast<void*>(::GetProcAddress(module, name)));
            return outFunction != nullptr;
        }

        /// @brief Media Foundation の呼び出しが失敗したときの Error の文（形式が違う、壊れている、コーデックが無い）。
        [[nodiscard]] std::string FormatApiFailure(std::string_view sourceText, std::string_view api, HRESULT result) {
            return std::format("failed: cannot decode the sound ({}) with Media Foundation ({}, hr=0x{:08X}); the file may be broken or in an unsupported format, or its codec may be missing (Windows N editions: install the Media Feature Pack).",
                sourceText, api, static_cast<unsigned int>(result));
        }

        /// @brief 解く前や解いた後に分かる、使えない中身の Error の文。
        [[nodiscard]] std::string FormatUnusableSound(std::string_view sourceText, std::string_view reason) {
            return std::format("failed: cannot decode the sound ({}): {}.", sourceText, reason);
        }

        /// @brief Media Foundation の言う長さ（100 ナノ秒の単位）を読む。
        /// @return 分からなければ 0
        [[nodiscard]] std::uint64_t ReadDurationTicks(IMFSourceReader& reader) {
            PROPVARIANT duration;
            ::PropVariantInit(&duration);
            std::uint64_t ticks = 0;
            if (SUCCEEDED(reader.GetPresentationAttribute(static_cast<DWORD>(MF_SOURCE_READER_MEDIASOURCE), MF_PD_DURATION, &duration)) && duration.vt == VT_UI8) {
                ticks = duration.uhVal.QuadPart;
            }
            (void)::PropVariantClear(&duration);
            return ticks;
        }

        /// @brief 読み手が今出す形（チャンネル、周波数、ビット）を、型の属性から読んで、鳴らせる形かを確かめる。
        /// @param reader      読み手（16 ビットの PCM を頼んだ後）
        /// @param audioStream 音のストリームの番号
        /// @param sourceText  ログに出すパス
        /// @param outError    読めないか、鳴らせない形のときの Error の文（ログは TryDecode が出す）
        /// @return 読めないか、鳴らせない形（3 チャンネル以上、周波数が範囲の外、16 ビットでない）なら std::nullopt
        [[nodiscard]] std::optional<SoundFormat> TryReadOutputFormat(IMFSourceReader& reader, DWORD audioStream, std::string_view sourceText, std::string& outError) {
            ComPtr<IMFMediaType> outputType;
            UINT32 channelCount = 0;
            UINT32 sampleRate = 0;
            UINT32 bitsPerSample = 0;
            HRESULT result = reader.GetCurrentMediaType(audioStream, outputType.GetAddressOf());
            if (SUCCEEDED(result)) {
                result = outputType->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &channelCount);
            }
            if (SUCCEEDED(result)) {
                result = outputType->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &sampleRate);
            }
            if (SUCCEEDED(result)) {
                result = outputType->GetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, &bitsPerSample);
            }
            if (FAILED(result)) {
                outError = FormatApiFailure(sourceText, "IMFSourceReader::GetCurrentMediaType", result);
                return std::nullopt;
            }
            if (channelCount < 1 || channelCount > 2) {
                outError = FormatUnusableSound(sourceText, std::format("{} channels are not supported (only mono and stereo can be read; export the sound in stereo)", channelCount));
                return std::nullopt;
            }
            if (sampleRate < kMinimumSoundSampleRate || sampleRate > kMaximumSoundSampleRate) {
                outError = FormatUnusableSound(sourceText, std::format("the sample rate {} Hz is outside {}..{} Hz", sampleRate, kMinimumSoundSampleRate, kMaximumSoundSampleRate));
                return std::nullopt;
            }
            if (bitsPerSample != kBitsPerSample) {
                outError = FormatUnusableSound(sourceText, std::format("the decoder returned {} bits per sample instead of {}", bitsPerSample, kBitsPerSample));
                return std::nullopt;
            }
            return SoundFormat{ static_cast<std::uint16_t>(channelCount), sampleRate, static_cast<std::uint16_t>(kBitsPerSample), false };
        }

        /// @brief MP3 を解いた音の、頭と終わりの余りを切る（タグの数が中身と合うときだけ）。
        /// @param samples    解いた音（切った物に書き換える）
        /// @param fileBytes  MP3 のファイルの中身
        /// @param blockAlign 1 フレームのバイトの数
        /// @param sourceText ログに出すパス
        /// @return タグの数が中身と合わなくて切らなかったときの Warn の文（呼ぶ側が出す）。切ったか、切る材料が無ければ空
        [[nodiscard]] std::string TrimMp3Remainders(std::vector<std::byte>& samples, std::span<const std::byte> fileBytes, std::size_t blockAlign, std::string_view sourceText) {
            const std::optional<Mp3GaplessInfo> info = ReadMp3GaplessInfo(fileBytes);
            if (!info) {
                return {}; // 切る材料（LAME の続きのあるタグ）が無い。そのまま使う
            }
            const std::uint64_t decodedFrameCount = samples.size() / blockAlign;
            const Mp3TrimDecision decision = DecideMp3Trim(*info, decodedFrameCount);
            switch (decision.m_kind) {
            case Mp3TrimKind::Trim: {
                const auto skipEnd = samples.begin() + static_cast<std::ptrdiff_t>(decision.m_skipFrameCount * blockAlign);
                samples.erase(samples.begin(), skipEnd);
                samples.resize(static_cast<std::size_t>(decision.m_keepFrameCount * blockAlign));
                break;
            }
            case Mp3TrimKind::AlreadyTrimmed:
                break;
            case Mp3TrimKind::Mismatch:
                if (info->m_countedFrameCount != info->m_taggedFrameCount) {
                    return std::format("the MP3 ({}) was not trimmed: it has {} MP3 frames but its LAME tag says {}; a looped sound may have a short gap (the file may be truncated or edited).",
                        sourceText, info->m_countedFrameCount, info->m_taggedFrameCount);
                }
                if (decodedFrameCount == decision.m_expectedWithTagFrame || decodedFrameCount == decision.m_expectedWithoutTagFrame) {
                    // 長さは合うが、頭の余りを飛ばすと音が残らない（MP3 のフレームが 1〜2 個の、ごく短いファイル）
                    return std::format("the MP3 ({}) was not trimmed: it is too short ({} frames decoded) to remove its encoder delay.", sourceText, decodedFrameCount);
                }
                return std::format("the MP3 ({}) was not trimmed: the decoded length ({} frames) does not match its LAME tag ({} or {} frames expected); a looped sound may have a short gap.",
                    sourceText, decodedFrameCount, decision.m_expectedWithTagFrame, decision.m_expectedWithoutTagFrame);
            }
            return {};
        }
    } // namespace

    std::size_t ComputeDecodedSoundReserveSize(std::uint64_t durationTicks, std::uint32_t sampleRate, std::size_t blockAlign, std::size_t inputSize) {
        // 秒と端数に分けて掛ける（周波数は 200,000 Hz まで、フレームは 4 バイトまでなので、64 ビットであふれない）
        const std::uint64_t frameCount = durationTicks / kTicksPerSecond * sampleRate + durationTicks % kTicksPerSecond * sampleRate / kTicksPerSecond;
        const std::uint64_t paddedFrameCount = frameCount + frameCount / 8 + sampleRate; // 8 分の 1 と 1 秒分の余裕
        const std::size_t limit = std::min({ kReserveLimit, inputSize * kReserveInputRatio, kMaximumSoundDataSize });
        return static_cast<std::size_t>(std::min<std::uint64_t>(paddedFrameCount * blockAlign, limit));
    }

    MediaFoundationDecoder::MediaFoundationDecoder() = default;

    MediaFoundationDecoder::~MediaFoundationDecoder() { Finalize(); }

    bool MediaFoundationDecoder::Initialize() {
        if (m_isStarted) {
            return true;
        }
        // CPP-ERR-003 は「失敗のログを出してから片付ける」だが、ここではログを出さず、理由を覚えるだけにする（ヘッダーの @note）
        const auto fail = [this](std::string reason) {
            Finalize();
            m_unavailableReason = std::move(reason);
            return false;
        };
        m_unavailableReason.clear();
        m_binding = std::make_unique<Binding>();

        // System32 だけを探す（exe の横や作業フォルダに置かれた同じ名前の DLL を読まない）
        m_binding->m_platform = ::LoadLibraryExW(kPlatformDllName, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (m_binding->m_platform == nullptr) {
            const DWORD error = ::GetLastError();
            return fail(std::format("LoadLibraryExW({}) failed with error {}", WideToUtf8(kPlatformDllName), error));
        }
        m_binding->m_readWrite = ::LoadLibraryExW(kReadWriteDllName, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (m_binding->m_readWrite == nullptr) {
            const DWORD error = ::GetLastError();
            return fail(std::format("LoadLibraryExW({}) failed with error {}", WideToUtf8(kReadWriteDllName), error));
        }
        const char* missingFunction = nullptr;
        if (!TryFindFunction(m_binding->m_platform, "MFStartup", m_binding->m_startup)) {
            missingFunction = "MFStartup";
        }
        else if (!TryFindFunction(m_binding->m_platform, "MFShutdown", m_binding->m_shutdown)) {
            missingFunction = "MFShutdown";
        }
        else if (!TryFindFunction(m_binding->m_platform, "MFCreateMFByteStreamOnStream", m_binding->m_createByteStreamOnStream)) {
            missingFunction = "MFCreateMFByteStreamOnStream";
        }
        else if (!TryFindFunction(m_binding->m_platform, "MFCreateMediaType", m_binding->m_createMediaType)) {
            missingFunction = "MFCreateMediaType";
        }
        else if (!TryFindFunction(m_binding->m_readWrite, "MFCreateSourceReaderFromByteStream", m_binding->m_createSourceReaderFromByteStream)) {
            missingFunction = "MFCreateSourceReaderFromByteStream";
        }
        if (missingFunction != nullptr) {
            const DWORD error = ::GetLastError();
            return fail(std::format("GetProcAddress({}) failed with error {}", missingFunction, error));
        }

        const HRESULT result = m_binding->m_startup(MF_VERSION, MFSTARTUP_LITE);
        if (FAILED(result)) {
            return fail(std::format("MFStartup failed with hr=0x{:08X}", static_cast<unsigned int>(result)));
        }
        m_isStarted = true;
        return true;
    }

    void MediaFoundationDecoder::Finalize() {
        if (m_binding == nullptr) {
            return;
        }
        if (m_isStarted) {
            const HRESULT result = m_binding->m_shutdown();
            if (FAILED(result)) {
                ENGINE_LOG_WARN(std::format("MFShutdown failed (hr=0x{:08X}).", static_cast<unsigned int>(result)));
            }
            m_isStarted = false;
        }
        // 読んだ逆の順に手放す
        if (m_binding->m_readWrite != nullptr) {
            (void)::FreeLibrary(m_binding->m_readWrite);
        }
        if (m_binding->m_platform != nullptr) {
            (void)::FreeLibrary(m_binding->m_platform);
        }
        m_binding.reset();
    }

    std::optional<SoundClip> MediaFoundationDecoder::TryDecode(std::span<const std::byte> bytes, const std::filesystem::path& sourcePath, const std::atomic<bool>* cancelFlag) const {
        const std::string sourceText = PathToUtf8(sourcePath);
        if (!m_isStarted) {
            ENGINE_LOG_ERROR(std::format("failed: cannot decode the sound ({}) because Media Foundation is not available ({}); install the Media Feature Pack (Windows N editions) or convert the file to WAV.",
                sourceText, m_unavailableReason.empty() ? std::string_view("the decoder is not initialized") : std::string_view(m_unavailableReason)));
            return std::nullopt;
        }
        // Error と Warn は、この関数が出す（ログの発生元を TryDecode にする）。Decode は、失敗の文か、取り消されたことを返す
        DecodeOutcome outcome = Decode(bytes, sourceText, cancelFlag);
        if (!outcome.m_warning.empty()) {
            ENGINE_LOG_WARN(outcome.m_warning);
        }
        if (!outcome.m_clip && !outcome.m_isCancelled) {
            ENGINE_LOG_ERROR(outcome.m_error);
        }
        return std::move(outcome.m_clip);
    }

    MediaFoundationDecoder::DecodeOutcome MediaFoundationDecoder::Decode(std::span<const std::byte> bytes, const std::string& sourceText, const std::atomic<bool>* cancelFlag) const {
        DecodeOutcome outcome;
        const auto failAt = [&sourceText, &outcome](std::string_view api, HRESULT result) {
            outcome.m_error = FormatApiFailure(sourceText, api, result);
            return std::move(outcome);
        };
        const auto failBecause = [&sourceText, &outcome](std::string_view reason) {
            outcome.m_error = FormatUnusableSound(sourceText, reason);
            return std::move(outcome);
        };

        if (bytes.empty()) {
            return failBecause("the file is empty");
        }
        if (bytes.size() > std::numeric_limits<UINT>::max()) {
            return failBecause(std::format("the file is {} bytes, but at most {} bytes can be decoded", bytes.size(), std::numeric_limits<UINT>::max()));
        }

        // メモリの上のバイトを、Media Foundation が読める流れにする（SHCreateMemStream はバイトを写すので、bytes は呼び出しの間だけ生きていればよい）
        ComPtr<IStream> stream;
        stream.Attach(::SHCreateMemStream(reinterpret_cast<const BYTE*>(bytes.data()), static_cast<UINT>(bytes.size())));
        if (stream == nullptr) {
            return failBecause("SHCreateMemStream could not allocate the stream");
        }
        ComPtr<IMFByteStream> byteStream;
        HRESULT result = m_binding->m_createByteStreamOnStream(stream.Get(), byteStream.GetAddressOf());
        if (FAILED(result)) {
            return failAt("MFCreateMFByteStreamOnStream", result);
        }
        ComPtr<IMFSourceReader> reader;
        result = m_binding->m_createSourceReaderFromByteStream(byteStream.Get(), nullptr, reader.GetAddressOf());
        if (FAILED(result)) {
            return failAt("MFCreateSourceReaderFromByteStream", result);
        }

        // 最初の音のストリームだけを選ぶ
        const DWORD audioStream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM);
        result = reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS), FALSE);
        if (SUCCEEDED(result)) {
            result = reader->SetStreamSelection(audioStream, TRUE);
        }
        if (FAILED(result)) {
            return failAt("IMFSourceReader::SetStreamSelection", result);
        }

        // 元の形式が MP3 か（拡張子でなく、Media Foundation が見た中身。余りを切るかどうかに使う）
        bool isMp3 = false;
        {
            ComPtr<IMFMediaType> nativeType;
            GUID subtype{};
            if (SUCCEEDED(reader->GetNativeMediaType(audioStream, 0, nativeType.GetAddressOf())) && SUCCEEDED(nativeType->GetGUID(MF_MT_SUBTYPE, &subtype))) {
                isMp3 = subtype == MFAudioFormat_MP3;
            }
        }

        // 16 ビットの PCM を頼む（チャンネルの数と周波数は頼まないので、元のまま出る）
        ComPtr<IMFMediaType> wantedType;
        result = m_binding->m_createMediaType(wantedType.GetAddressOf());
        if (FAILED(result)) {
            return failAt("MFCreateMediaType", result);
        }
        result = wantedType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        if (SUCCEEDED(result)) {
            result = wantedType->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
        }
        if (SUCCEEDED(result)) {
            result = wantedType->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, kBitsPerSample);
        }
        if (FAILED(result)) {
            return failAt("IMFMediaType::SetGUID / SetUINT32", result);
        }
        result = reader->SetCurrentMediaType(audioStream, nullptr, wantedType.Get());
        if (FAILED(result)) {
            return failAt("IMFSourceReader::SetCurrentMediaType", result);
        }

        std::optional<SoundFormat> format = TryReadOutputFormat(*reader.Get(), audioStream, sourceText, outcome.m_error);
        if (!format) {
            return outcome;
        }
        std::size_t blockAlign = format->GetBlockAlign();

        std::vector<std::byte> samples;
        samples.reserve(ComputeDecodedSoundReserveSize(ReadDurationTicks(*reader.Get()), format->m_sampleRate, blockAlign, bytes.size()));
        std::uint32_t emptyReadCount = 0;
        for (;;) {
            // 取り消しは、Error にしないで戻る（呼ぶ側が印を見て「途中で取り消された」にする）
            if (cancelFlag != nullptr && cancelFlag->load(std::memory_order_relaxed)) {
                outcome.m_isCancelled = true;
                return outcome;
            }
            DWORD flags = 0;
            ComPtr<IMFSample> sample;
            result = reader->ReadSample(audioStream, 0, nullptr, &flags, nullptr, sample.GetAddressOf());
            if (FAILED(result)) {
                return failAt("IMFSourceReader::ReadSample", result);
            }
            if ((flags & MF_SOURCE_READERF_ERROR) != 0) {
                return failBecause("IMFSourceReader::ReadSample reported an error in the stream");
            }
            if ((flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) != 0) {
                // デコーダーが、解き始めてから出す形を決め直すことがある（中身を読んで初めて、周波数やチャンネルが分かる形式）。まだ何も積んで
                // いなければ、形を読み直して続ける。音を積んだ後に形が変わる物は扱わない（1 つの SoundClip は 1 つの形）
                if (!samples.empty()) {
                    return failBecause("the output format changed in the middle of the sound");
                }
                format = TryReadOutputFormat(*reader.Get(), audioStream, sourceText, outcome.m_error);
                if (!format) {
                    return outcome;
                }
                blockAlign = format->GetBlockAlign();
            }
            // 標本の無い合図（すき間の印）では sample が nullptr のまま返る
            if (sample != nullptr) {
                emptyReadCount = 0;
                ComPtr<IMFMediaBuffer> buffer;
                result = sample->ConvertToContiguousBuffer(buffer.GetAddressOf());
                if (FAILED(result)) {
                    return failAt("IMFSample::ConvertToContiguousBuffer", result);
                }
                BYTE* data = nullptr;
                DWORD length = 0;
                result = buffer->Lock(&data, nullptr, &length);
                if (FAILED(result)) {
                    return failAt("IMFMediaBuffer::Lock", result);
                }
                const bool isTooLarge = length > kMaximumSoundDataSize - samples.size();
                if (!isTooLarge) {
                    // 列を伸ばすときは、鳴らせる上の限りより大きく確保しない（標準の伸ばし方に任せると、限りの手前で、限りを超える大きさを頼む）
                    if (length > samples.capacity() - samples.size()) {
                        const std::size_t neededSize = samples.size() + length;
                        samples.reserve(std::min(std::max(neededSize, samples.capacity() + samples.capacity() / 2), kMaximumSoundDataSize));
                    }
                    const std::byte* const begin = reinterpret_cast<const std::byte*>(data);
                    samples.insert(samples.end(), begin, begin + length);
                }
                (void)buffer->Unlock();
                if (isTooLarge) {
                    return failBecause(std::format("the decoded sound is larger than {} bytes, which is the most that can be played", kMaximumSoundDataSize));
                }
            }
            else if ((flags & MF_SOURCE_READERF_ENDOFSTREAM) == 0 && ++emptyReadCount > kMaximumEmptyReadCount) {
                return failBecause("IMFSourceReader::ReadSample keeps returning no samples");
            }
            if ((flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0) {
                break;
            }
        }

        // フレームの大きさで割り切れない端は使わない（Media Foundation は、フレームの単位で返す）
        samples.resize(samples.size() - samples.size() % blockAlign);
        if (samples.empty()) {
            return failBecause("the file has no sound");
        }
        if (isMp3) {
            outcome.m_warning = TrimMp3Remainders(samples, bytes, blockAlign, sourceText);
        }
        // 見積もりが長すぎて確保が大きく余ったときは、余りを返す（SoundClip はキャッシュに残る）
        if (samples.capacity() - samples.size() > samples.size() / 4) {
            samples.shrink_to_fit();
        }
        outcome.m_clip.emplace(*format, std::move(samples), sourceText);
        return outcome;
    }
} // namespace Engine
