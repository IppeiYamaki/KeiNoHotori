#include "Engine/Core/GameEntry.h"

#include <memory>

#include "Game/GameMain.h"

// Game のモジュールの入口（エンジン化の E4 ①。Engine/Core/GameEntry.h）。エディターの構成では Game.dll が出す関数、Release では実行ファイルが直に呼ぶ関数。
// C の関数の境目なので、持ち主を生のポインタで渡す（受け取った側は FW12_DestroyGame を消し方にした std::unique_ptr で持つ。CPP-OWN-001）
Engine::IGame* FW12_CreateGame() {
    return std::make_unique<GameMain>().release();
}

void FW12_DestroyGame(Engine::IGame* game) {
    std::unique_ptr<Engine::IGame> owned(game);
}
