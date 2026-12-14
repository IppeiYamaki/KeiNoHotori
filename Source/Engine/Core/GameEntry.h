#pragma once

/// @file  Game のモジュールの入口（エンジン化の E4 ①。ADR-0009）。
/// @note  Game は `FW12_CreateGame` と `FW12_DestroyGame` を 1 つずつ定義する（`Source/Game/GameEntry.cpp`）。
///        - エディターの構成（Debug と Development。ENGINE_SPLIT_MODULES が 1）: Game は Game.dll になり、2 つの関数を DLL から出す。
///          実行ファイル（Source/Main.cpp）は Game.dll を LoadLibrary で読み、GetProcAddress で関数を引く。
///        - Release: Game は静的ライブラリで、実行ファイルが 2 つの関数を直に呼ぶ（1 つの exe）。
///        作った IGame は、同じモジュールの FW12_DestroyGame で消す（作ったモジュールの delete で消すため）。

namespace Engine {
    class IGame;

    /// @brief Game を作る関数の形（作れなければ nullptr）。
    using CreateGameFunction = IGame* (*)();
    /// @brief Game を消す関数の形（nullptr を渡してもよい）。
    using DestroyGameFunction = void (*)(IGame* game);

    /// @brief DLL から引く関数の名前（GetProcAddress に渡す）。
    inline constexpr char kCreateGameFunctionName[] = "FW12_CreateGame";
    inline constexpr char kDestroyGameFunctionName[] = "FW12_DestroyGame";
} // namespace Engine

#if ENGINE_SPLIT_MODULES
#define ENGINE_GAME_ENTRY extern "C" __declspec(dllexport)
#else
#define ENGINE_GAME_ENTRY extern "C"
#endif

/// @brief Game を作る（Game が定義する）。
ENGINE_GAME_ENTRY Engine::IGame* FW12_CreateGame();
/// @brief FW12_CreateGame で作った Game を消す（Game が定義する）。
ENGINE_GAME_ENTRY void FW12_DestroyGame(Engine::IGame* game);
