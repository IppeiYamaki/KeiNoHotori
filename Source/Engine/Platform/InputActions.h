#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Engine/Platform/Input.h"
#include "Engine/Utility/Math/Vector2.h"

namespace Engine {
    /// @brief 操作の種類（操作の値をどう読むか）。
    enum class InputActionKind : std::uint8_t {
        Button, ///< 押している / このフレームで押された / このフレームで離された（IsDown / IsPressed / IsReleased）
        Axis1D, ///< 1 次元の軸（GetAxis。押す物の複合は −1〜1。スティックの成分は −1〜1（Positive* / Negative* はその半分の 0〜1）、トリガーは 0〜1、マウスの動きとホイールはそのまま）
        Axis2D, ///< 2 次元の軸（GetAxis2D。押す物の複合は長さ 1 まで。スティックは長さ 0〜1、マウスの動きはそのまま）
    };

    /// @brief 組の持ち手（InputActions::AddMap が返す小さい整数。既定は無効）。
    struct InputActionMapId final {
        static constexpr std::uint32_t kInvalid = 0xFFFFFFFFu;
        std::uint32_t m_index = kInvalid;

        [[nodiscard]] constexpr bool IsValid() const { return m_index != kInvalid; }
        [[nodiscard]] constexpr bool operator==(const InputActionMapId&) const = default;
    };

    /// @brief 操作の持ち手（InputActions::AddAction と FindAction が返す小さい整数。既定は無効）。
    /// @note  Game は enum や定数（Scene は OnLoad で FindAction で引いた物）で持ち、文字列を毎フレーム引かない。
    struct InputActionId final {
        static constexpr std::uint32_t kInvalid = 0xFFFFFFFFu;
        std::uint32_t m_index = kInvalid;

        [[nodiscard]] constexpr bool IsValid() const { return m_index != kInvalid; }
        [[nodiscard]] constexpr bool operator==(const InputActionId&) const = default;
    };

    /// @brief 割り当ての元（キー、マウス、パッドのどれから値を読むか）。
    enum class InputSource : std::uint8_t {
        Key,                 ///< キー（InputBinding::m_code は Key の値）。押す物
        MouseButton,         ///< マウスのボタン（m_code は MouseButton の値）。押す物
        MouseMove,           ///< マウスの 1 フレームの動き（2 次元。ピクセル。y は下向き）
        MouseWheel,          ///< ホイール（1 次元。ノッチの数。奥へ回すと正）
        GamepadButton,       ///< パッドのボタン（m_code は GamepadButton の値）。押す物
        GamepadLeftStick,    ///< 左スティック（2 次元。遊びの後の倒し方。長さ 0〜1。y は上向き）
        GamepadRightStick,   ///< 右スティック（同じ）
        GamepadLeftTrigger,  ///< 左のトリガー（1 次元。遊びの後の引き方。0〜1）
        GamepadRightTrigger, ///< 右のトリガー（同じ）
    };

    /// @brief 元の値のどの部分を、操作のどの向きに入れるか。
    /// @note  押す物（キー、ボタン）は 0 / 1 の値で、Whole と X は +x、Y は +y、Positive* / Negative* は複合の 1 部分（WASD を Axis2D に、A / D を Axis1D に）。
    ///        1 次元の元（ホイール、トリガー）は、Whole と X は x に、Y は y に入れ、Positive* / Negative* はその半分だけを通す（符号はそのまま）。
    ///        2 次元の元（マウスの動き、スティック）は、Whole はそのまま（Axis1D には x）、X と Y はその成分だけ、Positive* / Negative* はその成分の半分だけ。
    enum class InputAxisPart : std::uint8_t {
        Whole,     ///< 元の値をそのまま
        X,         ///< x の成分だけ（2 次元の元を Axis1D に）
        Y,         ///< y の成分だけ
        PositiveX, ///< +x（押す物なら +1。1 次元と 2 次元の元なら x の正の半分）
        NegativeX, ///< −x（押す物なら −1。元なら x の負の半分）
        PositiveY, ///< +y
        NegativeY, ///< −y
    };

    /// @brief スティックとトリガーの左右。
    enum class GamepadSide : std::uint8_t {
        Left,
        Right,
    };

    /// @brief 1 本の割り当て（操作に何本でも付ける。公開の集成体で、保存と窓はこの値を読む）。
    struct InputBinding final {
        /// @brief パッドの番号の「どれでも」（つながっている全部のパッドを見る。ボタンは OR、スティックとトリガーは最も大きい倒し方）。
        static constexpr std::uint8_t kAnyGamepad = 0xFF;

        InputSource m_source = InputSource::Key;     ///< 元
        std::uint16_t m_code = 0;                    ///< Key / MouseButton / GamepadButton の値（ほかの元では 0）
        InputAxisPart m_part = InputAxisPart::Whole; ///< 元の値のどの部分を、操作のどの向きに入れるか
        float m_scale = 1.0f;                        ///< 倍率（マウスの動きの感度など。押す物にも掛かる）
        std::uint8_t m_gamepadIndex = kAnyGamepad;   ///< パッドの番号（0〜Input::kGamepadCount − 1 か kAnyGamepad。パッドの元だけ）

        [[nodiscard]] static InputBinding FromKey(Key key, InputAxisPart part = InputAxisPart::Whole);
        [[nodiscard]] static InputBinding FromMouseButton(MouseButton button, InputAxisPart part = InputAxisPart::Whole);
        [[nodiscard]] static InputBinding FromMouseMove(float scale = 1.0f, InputAxisPart part = InputAxisPart::Whole);
        [[nodiscard]] static InputBinding FromMouseWheel(float scale = 1.0f, InputAxisPart part = InputAxisPart::Whole);
        [[nodiscard]] static InputBinding FromGamepadButton(GamepadButton button, InputAxisPart part = InputAxisPart::Whole, std::uint8_t gamepadIndex = kAnyGamepad);
        [[nodiscard]] static InputBinding FromGamepadStick(GamepadSide side, InputAxisPart part = InputAxisPart::Whole, std::uint8_t gamepadIndex = kAnyGamepad);
        [[nodiscard]] static InputBinding FromGamepadTrigger(GamepadSide side, InputAxisPart part = InputAxisPart::Whole, std::uint8_t gamepadIndex = kAnyGamepad);

        /// @brief 押す物（キー、マウスのボタン、パッドのボタン）か。
        [[nodiscard]] bool IsDigital() const;

        /// @brief パッドの元か。
        [[nodiscard]] bool IsGamepad() const;

        [[nodiscard]] constexpr bool operator==(const InputBinding&) const = default;
    };

    /// @brief 割り当ての短い英語の文（"Space"、"Pad A (any)"、"Left stick (any) Y"、"Mouse move x0.10"、"D +X"。窓と記録に使う）。
    [[nodiscard]] std::string DescribeBinding(const InputBinding& binding);

    /// @brief 名前付きの操作（Game の「ジャンプ」「進む」をキー・マウス・パッドの割り当てで読む層）。
    /// @note  Application が所有して Input を借り、毎フレーム Update で全部の操作の値を決める（static にしない。FW12-ARC-006）。
    ///        組（AddMap）に操作（AddAction。Button / Axis1D / Axis2D）を登録し、操作に割り当て（AddBinding。何本でも）を付ける。
    ///        組は SetMapEnabled で切り替える（無効の組の操作は押していない・0。無効にしたフレームに押していた操作は「離された」になる）。
    ///        読むのは Component なら GetInputActions()（const。FW12-ARC-005 の入力として EngineServices に置く）、Scene の外なら
    ///        Application::GetInputActions()（登録と割り当ての変更もこちら）。
    ///        値の決め方: 割り当てごとに元の値を読んで倍率を掛け、部分で向きを決める。押す物の複合は操作の中で足してから長さ 1 に収め（Axis1D は −1〜1）、
    ///        スティックは元の倒し方（長さ 0〜1、成分は −1〜1）、トリガーは 0〜1、マウスの動きとホイールはそのまま。足し合わせた後は収めない。Button に押す物以外を割り当てたときは、
    ///        値が kButtonPressPoint 以上で押している。Axis に押す物を割り当てたときは 0 / 1。
    ///        押された・離された: 押している = どれかの割り当てが押している。押された = 前の Update で押していなかった かつ 新しい押しがある
    ///        （どれかの押す物がこのフレームで押された か、押す物でない元が押す点を越えた）。離された = 押していない かつ（前の Update で押していた か、
    ///        新しい押しがある）。2 本の割り当てを同時に押しても押されたは 1 回で、1 フレームの中で押して離したタップは押された・離されたの両方、
    ///        1 フレームの中で離して押し直したときは Input と同じく 3 つとも true。押したまま組を有効に戻したとき、取られている印が外れたとき、聞き終えた
    ///        次のフレームは、押しているが押されたにはならない（メニューを閉じたボタンや取り消しの Esc で、そのまま次の操作が動かないように）。
    ///        Input の取られている印（ImGui がキーボードやマウスを使っている間）は、元の値が 0 になる形でそのまま効く（押したままだった操作は「離された」になる）。
    ///        「次に押された物を割り当てる」（ListenForNextBinding）は、押す物だけを聞く。聞いている間は全部の操作が押していない・0。
    ///        主のスレッドからだけ使う。取り除く口は無い（起動時に登録して、終わりまで持つ）。
    class InputActions final {
    public:
        /// @brief 押す物でない元（トリガー、スティックの成分）を Button に割り当てたときに、押しているとみなす値。
        static constexpr float kButtonPressPoint = 0.5f;

        /// @param input 読む Input（借用。この InputActions より長く生きている）
        explicit InputActions(const Input& input);
        InputActions(const InputActions&) = delete;
        InputActions& operator=(const InputActions&) = delete;

        // ---- 登録（Game の IGame::OnInitialize で） ----

        /// @brief 組を足す（既定は有効）。
        /// @param name 名前（UTF-8。ほかの組と重ならない。重なればアサートで知らせ、前の組の持ち手を返す）
        [[nodiscard]] InputActionMapId AddMap(std::string_view name);

        /// @brief 操作を足す。
        /// @param map  属する組（無効か範囲の外ならアサートで知らせ、無効の持ち手を返す）
        /// @param name 名前（UTF-8。全部の組を通してほかの操作と重ならない。重なればアサートで知らせ、前の操作の持ち手を返す）
        /// @param kind 種類
        [[nodiscard]] InputActionId AddAction(InputActionMapId map, std::string_view name, InputActionKind kind);

        /// @brief 操作に割り当てを足す。
        /// @return 足した割り当ての番号（操作が無効ならアサートで知らせ、0）
        std::size_t AddBinding(InputActionId action, const InputBinding& binding);

        /// @brief 割り当てを置き換える（番号が範囲の外ならアサートで知らせ、何もしない）。
        void SetBinding(InputActionId action, std::size_t bindingIndex, const InputBinding& binding);

        /// @brief 操作の割り当てを全部消す。
        void ClearBindings(InputActionId action);

        /// @brief 名前から組の持ち手（無ければ std::nullopt。大文字と小文字を区別する）。
        [[nodiscard]] std::optional<InputActionMapId> FindMap(std::string_view name) const;

        /// @brief 名前から操作の持ち手（無ければ std::nullopt。Scene の OnLoad で 1 回引いて覚える）。
        [[nodiscard]] std::optional<InputActionId> FindAction(std::string_view name) const;

        // ---- 組 ----

        /// @brief 組の有効・無効（次の Update から効く）。
        void SetMapEnabled(InputActionMapId map, bool isEnabled);
        [[nodiscard]] bool IsMapEnabled(InputActionMapId map) const;

        // ---- 読む（Update で決めた値。Button は Button の操作だけ、Axis は Axis の操作だけに使う。種類が合わなければアサートで知らせて false か 0） ----

        [[nodiscard]] bool IsDown(InputActionId action) const;
        [[nodiscard]] bool IsPressed(InputActionId action) const;
        [[nodiscard]] bool IsReleased(InputActionId action) const;
        [[nodiscard]] float GetAxis(InputActionId action) const;
        [[nodiscard]] Vector2 GetAxis2D(InputActionId action) const;

        // ---- 一覧（窓と保存用。操作の持ち手は 0〜GetActionCount() − 1 の番号） ----

        [[nodiscard]] std::size_t GetMapCount() const { return m_maps.size(); }
        [[nodiscard]] std::string_view GetMapName(InputActionMapId map) const;
        [[nodiscard]] std::size_t GetActionCount() const { return m_actions.size(); }
        [[nodiscard]] std::string_view GetActionName(InputActionId action) const;
        [[nodiscard]] InputActionKind GetActionKind(InputActionId action) const;
        [[nodiscard]] InputActionMapId GetActionMap(InputActionId action) const;
        [[nodiscard]] std::size_t GetBindingCount(InputActionId action) const;
        [[nodiscard]] InputBinding GetBinding(InputActionId action, std::size_t bindingIndex) const;

        // ---- 毎フレーム ----

        /// @brief 全部の操作の値と押された・離されたを決める（1 フレームに 1 回。Application が、Input の取られている印を立てた後、Scene の更新の前に呼ぶ）。
        void Update();

        // ---- 次に押された物を割り当てる（キー設定の画面の材料） ----

        /// @brief 次の Update から、押された物（キー、マウスのボタン、パッドのボタン）を探し、最初に見つけた物でその番号の割り当ての元を置き換える。
        /// @param action       操作
        /// @param bindingIndex 置き換える割り当ての番号（範囲の外ならアサートで知らせ、聞かない）
        /// @param cancelKey    このキーが押されたら変えずに止める（std::nullopt なら無し）
        /// @note  部分と倍率は前の割り当てのまま。パッドの番号は、前の割り当てがパッドの物ならその番号、そうでなければ kAnyGamepad。
        ///        聞いている間は、全部の操作が押していない・0（聞いた押しで操作が動かない）。見つける順は、キー → マウスのボタン → パッドのボタン。
        void ListenForNextBinding(InputActionId action, std::size_t bindingIndex, std::optional<Key> cancelKey = Key::Escape);
        [[nodiscard]] bool IsListening() const { return m_listening.has_value(); }
        void CancelListening() { m_listening.reset(); }

    private:
        struct Map {
            std::string m_name;
            bool m_isEnabled = true;
        };

        struct Action {
            std::string m_name;
            InputActionKind m_kind = InputActionKind::Button;
            InputActionMapId m_map;
            std::vector<InputBinding> m_bindings;
            Vector2 m_value;              ///< Axis1D は x、Axis2D は両方（Button は使わない）
            bool m_isDown = false;        ///< 最後の Update で押しているか
            bool m_isPressed = false;     ///< 最後の Update で押されたか
            bool m_isReleased = false;    ///< 最後の Update で離されたか
            bool m_wasAnalogDown = false; ///< 最後の Update で、押す物でない元（トリガー、スティックの成分）が押す点を越えていたか（組の有効・無効によらない）
        };

        /// @brief 聞いている割り当て。
        struct Listening {
            InputActionId m_action;
            std::size_t m_bindingIndex = 0;
            std::optional<Key> m_cancelKey;
        };

        /// @brief 1 つの操作の割り当てを全部読んだ結果。
        struct Reading {
            Vector2 m_digital;            ///< 押す物の複合（収める前。Axis だけ）
            Vector2 m_analog;             ///< 1 次元と 2 次元の元の和（Axis だけ）
            bool m_isDigitalDown = false; ///< どれかの押す物が押している（Button だけ）
            bool m_isAnalogDown = false;  ///< どれかの押す物でない元が押す点を越えている（Button だけ）
            bool m_anyPressed = false;    ///< どれかの押す物がこのフレームで押された（Button だけ）
            bool m_anyRepressed = false;  ///< どれかの押す物が、このフレームで離されて押し直された（Button だけ）
        };

        [[nodiscard]] bool IsMapValid(InputActionMapId map) const;
        [[nodiscard]] bool IsActionValid(InputActionId action) const;
        [[nodiscard]] bool IsKind(InputActionId action, InputActionKind kind) const;
        [[nodiscard]] Reading ReadBindings(const Action& action) const;
        void ReadDigitalBinding(const InputBinding& binding, InputActionKind kind, Reading& reading) const;
        void ReadAnalogBinding(const InputBinding& binding, InputActionKind kind, Reading& reading) const;
        [[nodiscard]] Vector2 ReadGamepadVector(const InputBinding& binding) const;
        [[nodiscard]] float ReadGamepadTrigger(const InputBinding& binding) const;
        void TakeListenedBinding();

        const Input* m_input = nullptr; ///< 借用
        std::vector<Map> m_maps;
        std::vector<Action> m_actions;
        std::optional<Listening> m_listening;
    };
} // namespace Engine
