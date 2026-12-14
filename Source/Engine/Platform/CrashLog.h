#pragma once

namespace Engine {
    /// @brief 落ちたときに、ログのファイルへ 1 行を書く口を置く（9e4b。SetUnhandledExceptionFilter、std::set_terminate、純粋仮想関数の呼び出しと
    ///        C ランタイムの不正な引数の口。Application::Initialize が、ログのファイルを開いた後に主のスレッドで呼ぶ）。
    /// @note  書く行は「[Error] Engine::CrashLog: crashed (exception 0xC0000005 at DirectX12_Framework.exe+0x1234AB). ...」（モジュールはファイルの名前だけで、
    ///        パスは出さない。手元の PDB で、オフセットからコードの行を引ける）。std::terminate は「terminated (std::terminate was called)」を書いて abort する。
    ///        デバッガーの下では呼ばれない（Debug を VS で動かすときは今のまま）。ミニダンプは作らない（9e4 の問 5 の A）。
    ///        例外のフィルターは、書いた後に EXCEPTION_CONTINUE_SEARCH を返す（Windows の既定の扱い（エラー報告）は今のまま）。
    ///        スタックの溢れでも書けるように、呼んだスレッドに 32 KiB のスタックの保証（SetThreadStackGuarantee）を置く。
    ///        書けない物: fail-fast で終わる物（/GS の検査、ヒープの壊れ、abort、__fastfail）は、フィルターを通らないので残らない。
    void InstallCrashLog();

    /// @brief 今のスレッドにも、std::terminate の口とスタックの保証を置く（MSVC の std::set_terminate はスレッドごとなので、ワーカーのスレッドの頭で呼ぶ。
    ///        WorkerThreads が呼ぶ）。InstallCrashLog の前（Tests12 など、置いていないとき）は何もしない。
    void InstallCrashLogForCurrentThread();
} // namespace Engine
