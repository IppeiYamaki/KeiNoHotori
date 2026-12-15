// 谷の試作の決まり（V1: 谷の形と歩ける範囲）。DOM に触らない。ブラウザーでも node でも動く。
// 座標: x は西 → 東（0〜W-1 m）、z は北 → 南（0〜H-1 m）。高さ y は m。枡は 1 m。
// 数はどれも推測（地図の案は concept.md の「地図の配置」。歩いて確かめて直す）。
(function (root) {
  "use strict";

  const VERSION = "V4-2026-11-17";

  // ---- 既定の配置（地図の案） ----
  const DEFAULT_LAYOUT = {
    width: 181,            // x の枡の数（180 m）
    height: 351,           // z の枡の数（350 m）
    cell: 1.0,             // 枡の大きさ（m）
    seed: 1117,
    // 川の中心線（z, x）。上流（北）→ 下流（南西）。z は増えるだけ。
    riverLine: [
      [0, 97], [14, 93], [30, 92], [46, 92], [63, 96], [80, 109], [105, 107], [135, 93], [165, 80],
      [195, 74], [225, 80], [255, 78], [285, 62], [315, 46], [350, 36],
    ],
    // 川の区間の値（z, 水面の高さ, 水の幅, 中心の深さ, 東の河原の幅, 西の河原の幅）
    riverSections: [
      [0, 57.0, 7, 0.6, 0, 0],     // 段々の流れ（plunge が作り直す）
      [21, 48.0, 7, 0.6, 0, 0],
      [30, 30.0, 30, 3.8, 0, 0],   // 滝つぼ（plunge が池の形に作り直す）
      [60, 30.0, 17, 1.9, 3, 2],   // 滝つぼの出口（広く深くして、なめらかに流れ出るように）
      // ↓ z 60 より下の区間は、stepStream があれば makeStreamSections が作り直す（2026-11-24 の渓流への作り直し。下は前の穏やかな川の値）
      [66, 29.9, 12, 1.2, 3, 2],
      [76, 29.6, 11, 1.8, 4, 2],   // 上の淵（岩場）
      [88, 29.2, 9, 0.7, 5, 3],
      [95, 28.8, 12, 0.35, 8, 3],  // 瀬の始まり
      [120, 27.6, 13, 0.16, 10, 3], // 渡れる浅瀬 1（飛び石）
      [140, 26.8, 12, 0.4, 8, 3],
      [165, 26.5, 13, 1.2, 2, 3],  // 拠点の下
      [190, 26.4, 15, 2.3, 2, 3],  // 中の淵
      [210, 26.3, 12, 1.0, 6, 4],
      [235, 26.0, 16, 0.6, 12, 6], // 淀み
      [262, 25.8, 18, 0.16, 14, 8], // 渡れる浅瀬 2
      [285, 25.7, 18, 0.7, 10, 6],
      [305, 25.6, 16, 1.6, 2, 2],
      [318, 25.5, 16, 2.6, 0, 0],  // 峡谷の淵
      [350, 25.3, 16, 2.6, 0, 0],
    ],
    // 滝と滝つぼ（2026-11-17 のユーザーの頼みと手本の写真（赤目四十八滝の荷担滝）で形を決め、同じ日の「滝は見上げるように大きいものに」で大きくした。数はどれも推測）
    // 川は岩の切れ込みを段々に下り（cascade）、最後に苔むした大岩（rock）を挟んで二股の滝（chutes）になり、
    // 池のような滝つぼ（x, z, rx, rz）へ落ちる。滝の奥は見上げる苔の岩壁から山へ続き、池の脇は山の斜面、南東と南西は砂利の浜。
    plunge: {
      x: 92, z: 46, rx: 22, rz: 16,    // 滝つぼの中心と半径（m）
      surf: 30.0, depth: 3.8,          // 滝つぼの水面の高さと中心の深さ
      beach: 9,                        // 南東と南西の浜の幅
      wallTop: 58, wallReach: 16,      // 滝の奥の岩壁の上の高さ（滝の口より 10 m 上）と、池の脇の山の斜面が池から広がる幅
      lipZ: 28, topSurf: 48.0,         // 二股の滝の口の z と、その上の水面（落差 18 m。見上げる大きさ）
      chutes: [{ x: 83.4, half: 3.6 }, { x: 101.2, half: 4.0 }], // 左と右の滝の中心と半分の幅
      rock: { x: 92.3, half: 4.2, zStart: 22, top: 50.5, frontZ: 33 }, // 間の苔むした大岩（上流の端、上の高さ、前の面が池に沈む z）
      // 池の形（2026-11-17 のユーザーの「滝つぼの池はまんまるではなく少し複雑な形にして」）。
      // 楕円を角度ごとに出し入れする。角度は東 0、南 +90°、西 ±180°、北 -90°（ラジアン）。滝の側（北）はほとんど動かさない。
      // harmonics: 波の重ね合わせ（k 回の出入り、大きさ、ずれ）。features: 入り江（+）と岬（-）。islet: 入り江の苔の小さな岩の島
      shape: {
        harmonics: [{ k: 3, amp: 0.05, phase: 1.1 }, { k: 5, amp: 0.035, phase: 2.3 }, { k: 7, amp: 0.02, phase: 0.4 }],
        features: [
          { name: "南東の入り江", angle: 0.75, amp: 0.24, width: 0.28 },
          { name: "南西の入り江", angle: 2.2, amp: 0.14, width: 0.22 },
          { name: "西の苔の岩の岬", angle: 2.9, amp: -0.22, width: 0.15 },
          { name: "東の岩の張り出し", angle: -0.35, amp: -0.21, width: 0.25 },
        ],
        islet: { dx: 15, dz: 12, r: 2.0, h: 0.9 },
      },
      // 段々の流れ: 中心線 [z, x]、半分の幅、段（[段の始まりの z, その下の水面]）、二股の前の溜まりが広がり始める z
      cascade: { line: [[0, 97], [9, 95], [18, 91], [27, 92]], half: 3.5, steps: [[0, 57.0], [8, 54.0], [15, 51.0], [21, 48.0]], basinStart: 20, basinHalf: 12, basinX: 92.3 },
    },
    // 段になって落ちる渓流（2026-11-24 のユーザーの「参考画像として渡した画像みたいな川」「釣りとかができなくなっていいから」。
    // 手元の計画のフォルダの plan_fishing/final_gorge_stream.md の g1。数はどれも推測）。null なら riverSections の穏やかな川のまま。
    // from: ここより下流を作り直す z（滝つぼの出口）。surf: from の水面の高さ。widths: [z, 水の幅]。banks: [z, 東の河原, 西の河原]。
    // steps: [段の落ち口の z, 落差（m）, 落ち口の上を浅く渡れるか]。落差 3 m 以上は小さな滝（落ちる面を 3 行にする）。段の上は浅い瀬、下は小さな淵
    stepStream: {
      from: 60, surf: 30.0,
      widths: [[60, 17], [66, 12], [74, 8], [100, 6], [124, 9], [136, 4], [150, 7], [190, 5], [230, 8], [262, 9], [278, 4], [300, 7], [350, 10]],
      banks: [[60, 3, 2], [70, 2, 2], [100, 2, 1], [124, 3, 2], [150, 1, 1], [200, 2, 1], [262, 3, 3], [290, 1, 1], [350, 0, 0]],
      steps: [
        [74, 0.6], [88, 1.3], [101, 0.7], [112, 1.2], [124, 0.8, true], [138, 3.5], [154, 0.7], [167, 1.2], [180, 0.5], [193, 1.4],
        [206, 0.9], [219, 0.6], [232, 1.4], [245, 0.8], [266, 0.6, true], [280, 4.0], [298, 1.2], [312, 1.0],
      ],
      // 深さ（2026-12-10 のユーザーの頼み「川はもう少し深くできますか？浅すぎて微妙に感じます」で、瀬 0.3 → 0.45 m、平瀬 0.5 → 0.8 m、淵と峡谷の淵 +0.4 m。浅く渡れる所はそのまま。R2）
      riffleDepth: 0.45, crossingDepth: 0.15, lipDepth: 0.22, glideDepth: 0.8, poolDepthMin: 1.3, poolDepthMax: 2.6, landSmooth: 15,
      // 岸の下限の形（R1。2026-12-10 のユーザーの頼み「段差で川の方へ行けない。もう少し角度緩めて」）: 川から bankRiseUntil m までは上り、その先は bankFadeSlope で下りる（前は 8〜16 m で急に消え、崖になっていた）。
      // 落ち口の下では、上の段の水面から下流へ bankRampSlope の傾きで下ろす（前は水面の段と一緒に岸も切り立っていた）
      bankRiseUntil: 8, bankFadeSlope: 0.5, bankRampSlope: 0.5,
      // 水際の坂（2026-12-11 のユーザーの答え「この形で直す」）: 森の地面を、水面 + nearStart から nearSlope の傾き（0.51 = 27° ほど）で上がる線より高くしない。
      // 河原の上端より低くはしない。前は岸の下限（上流の水面 + 0.95）で、水際の 2〜3 m に 1.6〜1.8 m の段（57〜61°）が残り、川へ下りられなかった
      // 線の起点は、その所の水面（上の段の水面から下ろすと、滝のすぐ下で河原との間にまた段ができた。滝のすぐ横の 2〜3 行は、岸が川に沿って急になる）
      nearStart: 0.2, nearSlope: 0.51,
      canyonPool: { from: 326, depth: 3.0, width: 10 }, // 最後の段の後の、峡谷の深い淵（行き止まり）
    },
    // 川の中の大岩（渓流の岩。高さの絵に焼き、valley_rocks.json の channelRocks に書き出す。数と大きさは推測）
    channelRocks: { count: 80, tries: 6000, minR: 0.6, maxR: 1.8, minTop: 0.3, maxTop: 1.3, spacing: 2.5 },
    camp: { x: 135, z: 151, radius: 9, blend: 14 },
    // 見晴らしの大岩（東に坂の面があり、上に登れる）
    lookoutRock: { x: 126, z: 76, radius: 5, top: 3.5, rampLength: 11 },
    // 雨やどりの岩屋（2026-11-17 のユーザーの頼み「雨をしのげるような小さな洞窟（奥まで行けるようなものではない）を崖に付けたい」）。
    // 東の岩場のすそを、奥行き depth m・幅 width m だけ彫って床を作る（屋根の岩は高さの絵で表せないので、試作では板で置く。本番は FW12 の Mesh）
    shelter: { z: 124, depth: 4.5, width: 7, roofHeight: 2.8, roofOverhang: 1.5 },
    // 東の森の沢は 2026-11-17 のユーザーの「⑨の分岐の川は一旦はいらないです」で外した（null）。
    // 戻すときの形: { line: [[196, 84], [195, 100], [191, 125], [184, 148], [176, 160]]（[z, x]、下流 → 上流）, width: 1.6, ravine: 4.0, depth: 0.14, rise: 9.0 }
    stream: null,
    // 東の境目の線（入り組ませる）。線の先は山の斜面（mountain）で上る。height は峡谷で川に寄る崖の高さ
    eastCliff: { baseX: 165, wobble: 6, height: 20 },
    // 境目の山の斜面（2026-11-17 のユーザーの「もっと段々にしたり、山にありがちな登り用のない急こう配」）。
    // 山すそ（foot m）で少しずつ急になり、その先は、場所によって段々の岩場（岩の帯 band m と棚 period - band m を繰り返す）か、
    // 登れない急斜面（steepSlope。1 = 45°）で上る。上の方（topAfter m より先）はゆるむ。数は推測
    mountain: { foot: 6, footRise: 1.2, period: 7, band: 3, bandSlope: 1.8, ledgeSlope: 0.42, steepSlope: 1.0, topAfter: 36, topSlope: 0.35 },
    // 西岸の森（2026-11-17: 川の向かいをすぐ崖にせず、起伏のある森にする）。reach は川岸から森の奥の境目までの目安（m）
    westSide: { reach: 40, reachWobble: 14 },
    // 歩ける所の高低差（2026-11-17 のユーザーの「歩ける範囲にもう少し高低差があってもいいかも」）。数は推測
    // 東の森: 河岸段丘（段の縁の位置は川岸からの距離。高さ rise m を width m で上る。z で揺らす）と、小さな丘とくぼ地（knoll m）
    relief: { terraces: [{ at: 14, rise: 1.8, width: 5 }, { at: 34, rise: 2.4, width: 6 }], terraceWobble: 6, knoll: 2.6, westHill: 3.4 },
    // 見晴らしの丘（同じ日の「地形を斜めにして高台に行って景色を一望（川や森）できる場所」）。
    // 東の森の南の丘。北・東・南はなだらか（歩いて上れる）、川側（西）は切り立つ。頂上は平ら
    overlook: { x: 148, z: 246, height: 17, sigmaWest: 6, sigmaEast: 24, sigmaZ: 21, topRadius: 7 }, // 川側（西）は縁からすぐ切り立つ（上から川を見下ろせるように）
    // 森の大岩（登れない高さの岩を散らして、森に変化を付ける。数と大きさは推測）
    boulders: { count: 45, tries: 4000, minR: 1.8, maxR: 4.5, minH: 1.6, maxH: 4.5 },
    // 境目の物（2026-11-17 のユーザーの「おすすめで置く」。concept.md の「境目の作り方の案」のおすすめの組み合わせ）。
    // 境目の線から band m の帯に置く。東の森の奥: 巨木・倒木と根返り・笹藪。西岸の森の奥: 巨岩の重なり・シダの藪。数と大きさは推測
    props: {
      band: [2, 16],
      east: { giantTrees: 8, logs: 9, sasa: 10 },
      west: { rockPiles: 6, ferns: 9, giantTrees: 2 },
      tree: { trunkR: [1.0, 1.5], height: [26, 36], canopyR: [8, 12] },
      log: { length: [9, 15], radius: [0.55, 0.85], rootPlateR: [1.8, 2.8] },
      thicket: { rx: [4, 8], rz: [3, 6], core: 0.55, slowFactor: 0.4 }, // 中心の core（半径の割合）より内は通れない。外の輪は歩きが slowFactor 倍に遅くなる
      rockPile: { count: [3, 5], spread: 5, r: [2.0, 3.6], h: [3.0, 5.5] },
    },
    northCliff: { z: 6, height: 82 },
    canyon: { zStart: 296, zFull: 318 },
    walk: { maxSlopeDeg: 35, maxWaterDepth: 0.2, speed: 1.2 },
    // 見せ場の絵（基準の絵。V4）。場所・向き・時刻を決めて、段ごとに同じ絵を撮って見比べる（concept.md の「風景の質の守り方」）。
    // time は画面の時刻（morning 朝、day 昼、cloudy 曇り、evening 夕方、night 夜）。view は「ここに立つ」と同じ形
    shots: [
      { id: "morning_falls", name: "朝の滝つぼ", time: "morning", note: "南西の浜から、朝の霧の中の二股の滝を見上げる", view: { x: 88, z: 66, yaw: 0, look: 18 } },
      { id: "lookout_falls", name: "見晴らしの大岩から滝つぼ", time: "day", note: "昼。エメラルドの滝つぼ、苔の島、二股の滝としぶきの霧", view: { x: 126, z: 76, yaw: 322, look: -2 } },
      { id: "lookout_down", name: "見晴らしの大岩から下流", time: "day", note: "昼。上の淵から瀬へ下る川と、両岸の森", view: { x: 126, z: 76, yaw: 195, look: -8 } },
      { id: "riffle", name: "段の落ち口と飛び石", time: "day", note: "昼。苔の岩の間を段になって落ちる白い水", view: { x: 116, z: 112, yaw: 210, look: -10 } },
      { id: "shelter_rain", name: "岩屋から曇りの川", time: "cloudy", note: "曇り。雨やどりの岩屋の中から川の方を見る（雨の粒は後の段）", view: { shelter: true, yaw: 270, look: -2 } },
      { id: "camp_sunset", name: "拠点から夕日の峡谷", time: "evening", note: "夕方。拠点から南西の峡谷の方へ沈む夕日", view: { x: 135, z: 151, yaw: 232, look: -4 } },
      { id: "overlook_evening", name: "見晴らしの丘から夕方の淀み", time: "evening", note: "夕方。丘の縁から、逆光の淀みと山並み", view: { x: 143, z: 246, yaw: 285, look: -14 } },
      { id: "night_camp", name: "月夜の淵とランタン", time: "night", note: "夜。拠点のランタンとテントの奥から、月明かりの淵の方を見下ろす", view: { x: 141, z: 142, yaw: 232, look: -6 } },
    ],
    // 見せ場の印（地図の 1〜10）。note は画面の「印の一覧」に出す説明。view は「ここに立つ」で立つ位置と向き
    // （yaw は 0 が北、90 が東、180 が南。度。look は上下の向き。shelter: true は岩屋の床の上）
    markers: [
      { id: 1, name: "滝と滝つぼ", x: 112, z: 60, note: "段々の流れから、苔の岩の柱を挟んだ二股の滝（落差 約 18 m）が、池のような滝つぼへ落ちる。南西の浜から正面に見上げる", view: { x: 88, z: 66, yaw: 0, look: 24 } },
      { id: 2, name: "上の淵と岩場", x: 116, z: 80, note: "大岩の並ぶ淵。見晴らしの大岩（上に登れる）から、滝つぼと二股の滝、下流を見る", view: { x: 126, z: 76, yaw: 325, look: 2 } },
      { id: 3, name: "段の落ち口と飛び石", x: 104, z: 118, note: "苔の岩の間を段になって落ちる渓流。落ち口の上の浅い瀬で西岸へ渡れる（1 つ目）", view: { x: 116, z: 112, yaw: 210, look: -8 } },
      { id: 4, name: "拠点（テント）", x: 135, z: 151, note: "河岸段丘の上の平らな所。テント・ランタン・椅子。下の淵を見下ろし、南西に夕日", view: { x: 135, z: 151, yaw: 235, look: -6 } },
      { id: 5, name: "中の淵", x: 75, z: 190, note: "段の下の深い緑の小さな淵。東の岸の岩の上から眺める", view: { x: 88, z: 188, yaw: 265, look: -10 } },
      { id: 6, name: "段の続く流れと浅瀬", x: 78, z: 255, note: "段の続く流れと砂利の河原。落ち口の上の浅い瀬で西岸へ渡れる（2 つ目）。下流に小さな滝", view: { x: 96, z: 252, yaw: 250, look: -6 } },
      { id: 7, name: "峡谷の深い淵", x: 46, z: 325, note: "両岸が迫る岩の峡谷と、川幅いっぱいの深い淵（行き止まり）。川はこの先も山の間を続く", view: { x: 56, z: 308, yaw: 215, look: -6 } },
      { id: 8, name: "森の輪の小道", x: 150, z: 215, note: "東の森の踏み跡（試作では道をまだ描いていない）。奥は巨木・倒木・笹藪の先に山の斜面", view: { x: 150, z: 215, yaw: 95, look: 2 } },
      { id: 9, name: "雨やどりの岩屋", x: 150, z: 124, note: "東の岩場のすその浅い岩屋（奥まで行ける洞窟ではない）。入口から雨の川を眺める", view: { shelter: true, yaw: 270, look: -2 } },
      { id: 10, name: "見晴らしの丘", x: 148, z: 246, note: "川の水面から 約 27 m の丘の上。なだらかな斜面から上がり、川側の切り立った縁から、川・森・山並みを一望する", view: { x: 143, z: 246, yaw: 285, look: -16 } },
    ],
  };

  const KIND = { FOREST: 0, GRAVEL: 1, WATER: 2, CLIFF: 3, CEDAR: 4, CAMP: 5, STREAM: 6, ROCK: 7, FALLS: 8, MOSS: 9, STEEP: 10, SHELTER: 11 };
  const NO_WATER = -1000;

  // ---- 小さな道具 ----
  function clamp(v, a, b) { return v < a ? a : v > b ? b : v; }
  function lerp(a, b, t) { return a + (b - a) * t; }
  function smoothstep(a, b, v) { const t = clamp((v - a) / (b - a), 0, 1); return t * t * (3 - 2 * t); }

  function hash2(ix, iz, seed) {
    let h = (ix * 374761393 + iz * 668265263 + seed * 2246822519) >>> 0;
    h = Math.imul(h ^ (h >>> 13), 1274126177) >>> 0;
    h = (h ^ (h >>> 16)) >>> 0;
    return h / 4294967296;
  }
  function valueNoise(x, z, seed) {
    const ix = Math.floor(x), iz = Math.floor(z);
    const fx = x - ix, fz = z - iz;
    const ux = fx * fx * (3 - 2 * fx), uz = fz * fz * (3 - 2 * fz);
    const a = hash2(ix, iz, seed), b = hash2(ix + 1, iz, seed);
    const c = hash2(ix, iz + 1, seed), d = hash2(ix + 1, iz + 1, seed);
    return lerp(lerp(a, b, ux), lerp(c, d, ux), uz) * 2 - 1;
  }
  function fbm(x, z, seed, octaves) {
    let sum = 0, amp = 0.5, freq = 1;
    for (let i = 0; i < octaves; i++) { sum += amp * valueNoise(x * freq, z * freq, seed + i * 101); amp *= 0.5; freq *= 2; }
    return sum;
  }

  // 折れ線を z で引く（z は増えるだけ）。Catmull-Rom でなめらかにする。
  function sampleLineX(line, z) {
    const n = line.length;
    if (z <= line[0][0]) return line[0][1];
    if (z >= line[n - 1][0]) return line[n - 1][1];
    let i = 0;
    while (i < n - 2 && z > line[i + 1][0]) i++;
    const p0 = line[Math.max(i - 1, 0)], p1 = line[i], p2 = line[i + 1], p3 = line[Math.min(i + 2, n - 1)];
    const t = (z - p1[0]) / (p2[0] - p1[0]);
    const t2 = t * t, t3 = t2 * t;
    return 0.5 * ((2 * p1[1]) + (-p0[1] + p2[1]) * t + (2 * p0[1] - 5 * p1[1] + 4 * p2[1] - p3[1]) * t2 + (-p0[1] + 3 * p1[1] - 3 * p2[1] + p3[1]) * t3);
  }
  function sampleSections(sections, z) {
    const n = sections.length;
    if (z <= sections[0][0]) return sections[0].slice(1);
    if (z >= sections[n - 1][0]) return sections[n - 1].slice(1);
    let i = 0;
    while (i < n - 2 && z > sections[i + 1][0]) i++;
    const a = sections[i], b = sections[i + 1];
    const t = (z - a[0]) / (b[0] - a[0]);
    const out = [];
    for (let k = 1; k < a.length; k++) out.push(lerp(a[k], b[k], t));
    return out;
  }
  // 折れ線の値を z で線形に引く（[z, a, b, ...] の並び）
  function sampleKeys(keys, z) {
    const n = keys.length;
    if (z <= keys[0][0]) return keys[0].slice(1);
    if (z >= keys[n - 1][0]) return keys[n - 1].slice(1);
    let i = 0;
    while (i < n - 2 && z > keys[i + 1][0]) i++;
    const a = keys[i], b = keys[i + 1], t = (z - a[0]) / (b[0] - a[0]);
    return a.slice(1).map((v, k) => lerp(v, b[k + 1], t));
  }
  // 段の渓流の区間（stepStream）を、riverSections と同じ形 [z, 水面, 幅, 深さ, 東の河原, 西の河原] で作る。
  // 段ごとに、落ち口の 3 m 上から浅い瀬、落ち口（z）、1 m 下から小さな淵（落差が大きいほど深い）、6〜10 m 下でゆるい流れに戻る
  function makeStreamSections(L) {
    const S = L.stepStream;
    const keep = L.riverSections.filter(r => r[0] < S.from);
    const at = (z, surf, depth, widthScale) => {
      const [w] = sampleKeys(S.widths, z);
      const [be, bw] = sampleKeys(S.banks, z);
      return [z, surf, w * (widthScale || 1), depth, be, bw];
    };
    const out = keep.slice();
    let surf = S.surf;
    out.push(at(S.from, surf, 1.6));
    for (const [z0, drop, isCrossing] of S.steps) {
      const fallsRows = drop >= 3 ? 3 : 1;
      const poolDepth = clamp(S.poolDepthMin + drop * 0.35, S.poolDepthMin, S.poolDepthMax);
      out.push(at(z0 - 3, surf, isCrossing ? S.crossingDepth : S.riffleDepth, isCrossing ? 1.1 : 1));
      out.push(at(z0, surf, S.lipDepth, drop >= 3 ? 0.75 : 0.9));
      out.push(at(z0 + fallsRows, surf - drop, poolDepth, 1.05));
      out.push(at(z0 + fallsRows + 5, surf - drop, poolDepth, 1.15));
      out.push(at(z0 + fallsRows + 9, surf - drop - 0.05, S.glideDepth));
      surf -= drop + 0.05;
    }
    const CP = S.canyonPool;
    if (CP) {
      out.push([CP.from, surf, CP.width, CP.depth, 0, 0]);
      out.push([L.height - 1, surf, CP.width, CP.depth, 0, 0]);
    }
    else out.push(at(L.height - 1, surf, 0.8));
    return out;
  }
  // 段の落ちる面の行（z）と、その上下の水面（落ちる面は FALLS にする）
  function streamFallsRows(L) {
    const S = L.stepStream, rows = [];
    if (!S) return rows;
    let surf = S.surf;
    for (const [z0, drop] of S.steps) {
      const n = drop >= 3 ? 3 : 1;
      for (let k = 1; k <= n; k++) rows.push({ z: z0 + k, top: surf, bottom: surf - drop, t: k / (n + 1), drop });
      surf -= drop + 0.05;
    }
    return rows;
  }

  // 点から折れ線（[x, z] ではなく [z, x] の並び）までの距離と、沿った長さの割合
  function distToPolyline(px, pz, pts) {
    let best = Infinity, bestT = 0, total = 0;
    const lens = [];
    for (let i = 0; i < pts.length - 1; i++) { const dx = pts[i + 1][1] - pts[i][1], dz = pts[i + 1][0] - pts[i][0]; lens.push(Math.hypot(dx, dz)); total += lens[i]; }
    let acc = 0;
    for (let i = 0; i < pts.length - 1; i++) {
      const ax = pts[i][1], az = pts[i][0], bx = pts[i + 1][1], bz = pts[i + 1][0];
      const vx = bx - ax, vz = bz - az, len2 = vx * vx + vz * vz;
      let t = len2 > 0 ? ((px - ax) * vx + (pz - az) * vz) / len2 : 0;
      t = clamp(t, 0, 1);
      const d = Math.hypot(px - (ax + vx * t), pz - (az + vz * t));
      if (d < best) { best = d; bestT = (acc + lens[i] * t) / total; }
      acc += lens[i];
    }
    return { d: best, t: bestT };
  }

  // ---- 谷を作る ----
  function buildValley(layoutIn) {
    const L = Object.assign({}, DEFAULT_LAYOUT, layoutIn || {});
    const W = L.width, H = L.height, N = W * H;
    const height = new Float32Array(N);
    const water = new Float32Array(N).fill(NO_WATER);
    const kind = new Uint8Array(N);
    const riverX = new Float32Array(H), riverHalf = new Float32Array(H), riverSurf = new Float32Array(H);
    const eastLineX = new Float32Array(H), westLineX = new Float32Array(H); // 歩ける森の東と西の境目の線（山すその終わり）
    const seed = L.seed;
    let valleyShelter = null;
    let overlookTop = null;

    // 段の渓流（stepStream）なら、z 60 より下の区間を作り直す（L.riverSections を差し替える。ほかの決まりは同じ区間を読む）
    if (L.stepStream) L.riverSections = makeStreamSections(L);
    for (let z = 0; z < H; z++) {
      riverX[z] = sampleLineX(L.riverLine, z);
      const s = sampleSections(L.riverSections, z);
      riverSurf[z] = s[0]; riverHalf[z] = s[1] * 0.5;
    }
    // 地面（森・段丘・山すそ・峡谷の崖）は、川の水面を前後 landSmooth m でならした高さから作る（段で谷の床ごと段にならないように）。
    // 穏やかな川（stepStream が無い）では、水面と同じ
    const riverLand = new Float32Array(H);
    const smoothR = L.stepStream ? L.stepStream.landSmooth : 0;
    const smoothFrom = L.stepStream ? L.stepStream.from : H;
    for (let z = 0; z < H; z++) {
      if (z < smoothFrom) { riverLand[z] = riverSurf[z]; continue; }
      let sum = 0, n = 0;
      for (let k = Math.max(smoothFrom, z - smoothR); k <= Math.min(H - 1, z + smoothR); k++) { sum += riverSurf[k]; n++; }
      riverLand[z] = sum / n;
    }
    // 川の近くの森が水面より低くならないようにする、川からの距離あたりの上がり（穏やかな川は前と同じ 0.03。段の渓流は岸が切り立つ）
    const bankRiseAt = (z) => L.stepStream ? lerp(0.03, 0.35, smoothstep(L.stepStream.from, L.stepStream.from + 20, z)) : 0.03;
    // 岸の下限（川の水面 + 0.95 + 上がり × 川からの距離）。段の渓流では、川から 8〜16 m で効かなくする（遠くの森は、ならした高さのまま。段で谷の床ごと段にならないように）
    const SS = L.stepStream;
    // 水際の坂の上限（段の渓流だけ。e は水際からの距離、gravelTop は河原の上端の高さ）
    const nearCap = (surf, e, gravelTop) => Math.max(gravelTop, surf + SS.nearStart + SS.nearSlope * e);
    const bankFloor = (surf, f, bankRise) => SS
      ? surf + 0.95 + bankRise * Math.min(f, SS.bankRiseUntil) - SS.bankFadeSlope * Math.max(0, f - SS.bankRiseUntil)
      : surf + 0.95 + bankRise * f;
    // 岸の下限に使う水面（段の渓流では、上流の水面から下流へ bankRampSlope の傾きで下ろした値と、その所の水面の高い方。R1）
    const bankSurf = new Float32Array(H);
    for (let z = 0; z < H; z++) {
      let m = riverSurf[z];
      if (SS && z >= SS.from) {
        for (let k = Math.max(SS.from, z - 12); k < z; k++) { m = Math.max(m, riverSurf[k] - SS.bankRampSlope * (z - k)); }
      }
      bankSurf[z] = m;
    }

    // 西岸の森の奥の境目（川岸から）。地図の西の端まで 9 m は残す
    const westReach = (z, edgeX) => clamp(L.westSide.reach + L.westSide.reachWobble * fbm(z * 0.035, 4.3, seed + 61, 3) + 5 * Math.sin(z * 0.17), 10, edgeX - 9);
    // 東の崖の線（真っすぐにならないように、いくつかの波を重ねる）
    const eastCliffX = (z) => Math.min(174, L.eastCliff.baseX + L.eastCliff.wobble * Math.sin(z * 0.03) + 8 * fbm(z * 0.05, 1.7, seed + 67, 3) + 3 * Math.sin(z * 0.13));
    // 流れの向きに対する直角の距離にするための傾きの補正
    const cosAt = (z) => { const d = sampleLineX(L.riverLine, z + 1) - sampleLineX(L.riverLine, z - 1); return 1 / Math.sqrt(1 + (d * 0.5) * (d * 0.5)); };

    for (let z = 0; z < H; z++) {
      const sec = sampleSections(L.riverSections, z);
      const surf = sec[0], hw = sec[1] * 0.5, depth = sec[2], bankE = sec[3], bankW = sec[4];
      const land = riverLand[z];
      const bankRise = bankRiseAt(z);
      const cx = riverX[z], cs = cosAt(z);
      const canyonT = smoothstep(L.canyon.zStart, L.canyon.zFull, z);
      eastLineX[z] = eastCliffX(z);
      westLineX[z] = cx - (hw + bankW + westReach(z, cx - hw - bankW) * (1 - canyonT)) / cs;
      for (let x = 0; x < W; x++) {
        const i = z * W + x;
        const sx = (x - cx) * cs;          // 東が正
        const r = Math.abs(sx);
        const n1 = fbm(x * 0.045, z * 0.045, seed, 4);
        const n2 = fbm(x * 0.18, z * 0.18, seed + 7, 3);
        let h, k, wl = NO_WATER;

        if (r < hw) {
          // 川床（中心が深い）
          const q = r / hw;
          h = surf - 0.05 - (depth - 0.05) * Math.pow(Math.max(0, 1 - q * q), 0.7) + n2 * 0.08;
          k = KIND.WATER; wl = surf;
        } else {
          const bank = sx > 0 ? bankE : bankW;
          const e = r - hw;
          if (e < bank) {
            // 河原（砂利）
            h = surf + (L.stepStream ? 0.15 : 0.05) + (e / Math.max(bank, 0.001)) * 0.9 + n2 * 0.12; // 曲がり角の外側で水が寄っても越えない高さ（段の渓流は、段の下の波で越えないように少し高く）
            k = KIND.GRAVEL;
          } else {
            const f = e - bank;
            if (sx > 0) {
              // 東の森（ゆるく上る）
              h = land + 0.65 + 0.09 * f + 0.0006 * f * f + n1 * 1.4 + n2 * 0.25;
              // 河岸段丘（段の縁は z で揺れる）と、小さな丘とくぼ地
              for (const tr of L.relief.terraces) {
                const at = tr.at + L.relief.terraceWobble * fbm(z * 0.03, tr.at * 0.1, seed + 301, 2);
                h += tr.rise * smoothstep(at, at + tr.width, f);
              }
              h += L.relief.knoll * fbm(x * 0.035 + 7.3, z * 0.035, seed + 307, 3) * smoothstep(6, 16, f);
              k = KIND.FOREST;
              h += smoothstep(4.5, 2.0, bank) * smoothstep(0, 3, f) * 1.2; // 岸の段（拠点の下など。河原が狭い所ほど高い。急に切り替えると森に段差の線が出る）
              h = Math.max(h, bankFloor(bankSurf[z], f, bankRise)); // 岸に近い森が地面の揺らぎで水面より低くならないように（川の水があふれる）
              if (SS && z >= SS.from) h = Math.min(h, nearCap(surf, e, surf + 1.05)); // 水際の坂（河原の上端は surf + 0.15 + 0.9）
            } else {
              // 西岸の森（起伏のある広葉樹の森）→ 奥の急な斜面と崖（境目は仮）
              const wb = westReach(z, cx - hw - bank) * (1 - canyonT);
              const hill = L.relief.westHill * fbm(x * 0.028 + 3.1, z * 0.028, seed + 53, 3) + 1.2 * fbm(x * 0.08, z * 0.08, seed + 59, 2);
              h = land + 0.95 + 0.075 * f + Math.max(0, hill) + 0.3 * Math.min(0, hill) + n2 * 0.25;
              h = Math.max(h, bankFloor(bankSurf[z], f, bankRise)); // 岸に近い森が水面より低くならないように
              if (SS && z >= SS.from) h = Math.min(h, nearCap(surf, e, surf + 1.05)); // 水際の坂
              k = KIND.FOREST;
              if (f >= wb - L.mountain.foot) { h += mountainRise(L.mountain, f - wb, z, x, seed + 83); if (f >= wb) k = KIND.STEEP; }
            }
          }
        }

        // 東の境目: 入り組んだ線の先は、山すそから段々の岩場か登れない急斜面で上る
        const eLine = eastCliffX(z);
        if (x - eLine > -L.mountain.foot && k !== KIND.WATER) {
          const hm = h + mountainRise(L.mountain, x - eLine, z, x, seed + 81);
          if (x - eLine > 0) k = KIND.STEEP;
          h = lerp(hm, h, canyonT); // 峡谷では下の崖に任せる
        }
        // 峡谷では、東の崖が川に寄る
        if (canyonT > 0) {
          const ecx = lerp(eLine, cx + hw + 1.5, canyonT);
          if (x > ecx - 0.5) {
            const t = smoothstep(ecx - 0.5, ecx + 2.5, x) * canyonT;
            const top = land + 0.65 + 0.09 * (ecx - cx) + 0.0006 * (ecx - cx) * (ecx - cx) + L.eastCliff.height + n1 * 3 + (x - ecx) * 0.12;
            if (top > h) h = lerp(h, top, t);
          }
        }
        // 峡谷の西の崖も川に寄る
        if (canyonT > 0 && sx < 0) {
          const wcx = cx - hw - 1.5;
          if (x < wcx + 0.5) {
            const t = smoothstep(wcx + 0.5, wcx - 2.5, x) * canyonT;
            const top = land + 18 + n1 * 3;
            h = Math.max(h, lerp(h, top, t));
          }
        }
        // 北の崖（滝の切れ込みを残す）
        const ncz = L.northCliff.z + 2 * Math.sin(x * 0.1);
        if (z < ncz + 2.5) {
          const t = smoothstep(ncz + 2.5, ncz - 0.5, z);
          h = Math.max(h, lerp(h, L.northCliff.height + n1 * 3, t)); // 滝の切れ込みは plunge で彫る
        }

        height[i] = h; water[i] = wl; kind[i] = k;
      }
    }

    // 滝と滝つぼ（池のような淵、馬てい形の岩壁、南東の浜、滝の上の切れ込み、滝の面）
    carvePlunge(L, W, H, height, water, kind, seed);

    // 段の渓流の落ちる面（段々の流れと同じく、落ちる面の行を FALLS にし、上下の水面の間の高さに置く。流れを焼くときは落ちる水として扱う）
    for (const row of streamFallsRows(L)) {
      const z = row.z; if (z < 0 || z >= H) continue;
      const cx = riverX[z], hw = riverHalf[z];
      for (let x = Math.floor(cx - hw); x <= Math.ceil(cx + hw); x++) {
        if (x < 0 || x >= W) continue;
        const i = z * W + x;
        if (water[i] === NO_WATER) continue;
        height[i] = lerp(row.top, row.bottom, row.t) - 0.3;
        water[i] = height[i] + 0.3; kind[i] = KIND.FALLS;
      }
    }

    // 見晴らしの丘（頂上は平ら。川側は切り立ち、ほかはなだらか）
    if (L.overlook) {
      const O = L.overlook;
      const base = height[O.z * W + O.x];
      const top = base + O.height;
      for (let z = Math.max(0, O.z - 70); z < Math.min(H, O.z + 70); z++) for (let x = Math.max(0, O.x - 70); x < Math.min(W, O.x + 70); x++) {
        const i = z * W + x;
        if (water[i] !== NO_WATER) continue;
        const sx = x < O.x ? O.sigmaWest : O.sigmaEast;
        const r2 = ((x - O.x) / sx) ** 2 + ((z - O.z) / O.sigmaZ) ** 2;
        const flat = Math.hypot(x - O.x, z - O.z) < O.topRadius;
        const add = flat ? O.height : O.height * Math.exp(-0.5 * Math.max(0, Math.sqrt(r2) - O.topRadius / Math.max(sx, O.sigmaZ)) ** 2);
        const hh = height[i] + add * (1 - (height[i] - base) / Math.max(O.height * 3, 1) * 0); // 周りの地面にそのまま重ねる
        if (flat) { height[i] = Math.max(height[i], top + fbm(x * 0.4, z * 0.4, seed + 311, 2) * 0.1); if (kind[i] === KIND.FOREST || kind[i] === KIND.STEEP) kind[i] = KIND.FOREST; }
        else if (hh > height[i]) height[i] = hh;
      }
      overlookTop = { x: O.x, z: O.z, y: top };
    }

    // 拠点の段丘（平らにする）
    const C = L.camp;
    const campH = height[C.z * W + C.x]; // 今の高さで平らにする
    for (let z = Math.max(0, C.z - 40); z < Math.min(H, C.z + 40); z++) {
      for (let x = Math.max(0, C.x - 40); x < Math.min(W, C.x + 40); x++) {
        const i = z * W + x;
        if (kind[i] === KIND.WATER || kind[i] === KIND.GRAVEL) continue;
        const d = Math.hypot(x - C.x, z - C.z);
        if (d <= C.radius) { height[i] = campH; kind[i] = KIND.CAMP; }
        else if (d < C.radius + C.blend) {
          const t = smoothstep(C.radius + C.blend, C.radius, d);
          height[i] = lerp(height[i], campH, t);
        }
      }
    }

    // 雨やどりの岩屋（東の境目の岩場のすそを彫って、平らな床を作る。奥の岩の面は高くする）
    if (L.shelter) {
      const Sh = L.shelter, x0 = eastCliffX(Sh.z);           // 境目の線（山すその終わり）
      const floor = height[Sh.z * W + Math.round(x0 - 3)] + 0.15;
      for (let z = Math.floor(Sh.z - Sh.width * 0.5 - 6); z <= Math.ceil(Sh.z + Sh.width * 0.5 + 6); z++) {
        for (let x = Math.floor(x0 - 3); x <= Math.ceil(x0 + Sh.depth + 12); x++) {
          if (x < 0 || z < 0 || x >= W || z >= H) continue;
          const i = z * W + x;
          const u = (x - (x0 - 1)) / Sh.depth, w = (z - Sh.z) / (Sh.width * 0.5);
          const r = Math.hypot(Math.max(u, 0), w);               // 奥が丸い床
          if (r <= 1 && u >= -0.4) { height[i] = floor + fbm(x * 0.6, z * 0.6, seed + 97, 2) * 0.05; kind[i] = KIND.SHELTER; water[i] = NO_WATER; }
          else if (u > -0.4 && Math.abs(w) < 1 + 5 / (Sh.width * 0.5)) {
            // 岩屋を抱える岩の張り出し（前の面は入口の線、上は屋根より 7 m 高い。端は丸める）
            const edge = Math.max(0, Math.abs(w) - 1) * (Sh.width * 0.5) / 5;
            const top = floor + Sh.roofHeight + 7 + fbm(x * 0.3, z * 0.3, seed + 99, 2) * 1.2 - edge * edge * 5;
            if (top > height[i]) { height[i] = top; kind[i] = KIND.MOSS; }
          }
        }
      }
      valleyShelter = { x0: x0 - 1, z: Sh.z, floor, depth: Sh.depth, width: Sh.width, roofHeight: Sh.roofHeight, overhang: Sh.roofOverhang };
    }

    // 見晴らしの大岩（東に坂）
    const R = L.lookoutRock;
    const baseR = height[R.z * W + R.x];
    for (let z = R.z - 20; z <= R.z + 20; z++) {
      for (let x = R.x - 20; x <= R.x + 20; x++) {
        if (x < 0 || z < 0 || x >= W || z >= H) continue;
        const i = z * W + x;
        const d = Math.hypot(x - R.x, z - R.z);
        let rockH = -Infinity;
        if (d <= R.radius) rockH = baseR + R.top;
        else if (d <= R.radius + 1.5) rockH = baseR + R.top * (1 - (d - R.radius) / 1.5);
        // 東の坂（幅 3 m）
        const along = x - R.x - R.radius, across = Math.abs(z - R.z);
        if (along >= -1 && along <= R.rampLength && across <= 1.5) rockH = Math.max(rockH, baseR + R.top * (1 - Math.max(along, 0) / R.rampLength));
        if (rockH > height[i]) { height[i] = rockH; if (kind[i] !== KIND.CAMP) kind[i] = KIND.ROCK; if (water[i] !== NO_WATER && rockH > water[i]) water[i] = NO_WATER; }
      }
    }

    // 森の大岩（置いた物の値は、ゲームが岩の Mesh を同じ所に置くために書き出す。景色の段 s2a）
    const boulders = scatterBoulders(L, W, H, height, water, kind, seed, riverX, riverHalf);
    // 川の中の大岩（渓流の作り直しの g1。書き出す）
    const channelRocks = scatterChannelRocks(L, W, H, height, water, kind, seed, riverX, riverHalf, riverSurf);

    // 境目の物（巨木、倒木と根返り、笹藪、巨岩の重なり、シダの藪）
    const boundary = placeBoundaryProps({ L, W, H, height, water, kind, seed, eastLineX, westLineX, riverX, riverHalf, shelter: valleyShelter });

    // 東の沢（小さな谷を彫り、浅い水を流す。layout.stream が null なら作らない）
    const S = L.stream;
    if (S) for (let z = 0; z < H; z++) {
      for (let x = 0; x < W; x++) {
        const i = z * W + x;
        if (kind[i] === KIND.WATER || kind[i] === KIND.CAMP || kind[i] === KIND.FALLS) continue;
        const q = distToPolyline(x, z, S.line);
        if (q.d > S.ravine + S.width) continue;
        // 沢の水面は、川の水面（下流の端）から崖の下（上流の端）へ上る
        const zEnd = Math.round(S.line[0][0]);
        const low = riverSurf[zEnd] + 0.1;
        const surfS = lerp(low, low + S.rise, q.t);
        if (q.d <= S.width * 0.5) {
          const bed = surfS - S.depth;
          height[i] = Math.min(height[i], bed);
          water[i] = surfS; kind[i] = KIND.STREAM;
        } else {
          const t = smoothstep(S.width * 0.5 + S.ravine, S.width * 0.5, q.d);
          const target = surfS + 0.15;
          if (height[i] > target) height[i] = lerp(height[i], target, t);
        }
      }
    }

    // 崖の印（傾きが 50° より上）
    const slope = computeSlope(height, W, H, L.cell);
    for (let i = 0; i < N; i++) {
      if (kind[i] === KIND.WATER || kind[i] === KIND.STREAM || kind[i] === KIND.FALLS || kind[i] === KIND.MOSS || kind[i] === KIND.SHELTER) continue;
      if (slope[i] > Math.tan(50 * Math.PI / 180)) kind[i] = KIND.CLIFF;
    }

    const valley = { layout: L, W, H, cell: L.cell, height, water, kind, slope, riverX, riverHalf, riverSurf, shelter: valleyShelter,
      props: boundary.props, blocked: boundary.blocked, slow: boundary.slow, eastLineX, westLineX, overlook: overlookTop, version: VERSION, boulders, channelRocks, riverLand };
    valley.walk = computeWalkable(valley);
    return valley;
  }

  // 境目の山の斜面の高さ（境目の線からの距離 g m。負は手前の山すそ）。段々の岩場と急斜面を、z で混ぜる
  function mountainRise(M, g, z, x, s) {
    if (g <= -M.foot) return 0;
    if (g < 0) { const t = (g + M.foot) / M.foot; return M.footRise * t * t; } // 山すそ（少しずつ急になる。ここまでは歩ける）
    const rocky = smoothstep(-0.15, 0.3, fbm(z * 0.02 + 0.37 * s, 5.5, s, 2));  // 1: 段々の岩場、0: 草木の急斜面
    const gw = Math.max(0, g + 2.5 * fbm(z * 0.07, x * 0.07, s + 3, 2));        // 段の線を揺らす
    const top = (v, slope0) => v <= M.topAfter ? v * slope0 : M.topAfter * slope0 + (v - M.topAfter) * M.topSlope;
    // 草木の急斜面（約 45°。上の方はゆるむ）
    const steep = M.footRise + top(gw, M.steepSlope);
    // 段々の岩場（岩の帯 → 棚 → 岩の帯…）。上の方はゆるむ
    const per = M.band * M.bandSlope + (M.period - M.band) * M.ledgeSlope;
    const gt = Math.min(gw, M.topAfter);
    const n = Math.floor(gt / M.period), r = gt - n * M.period;
    let terr = M.footRise + n * per + (r < M.band ? r * M.bandSlope : M.band * M.bandSlope + (r - M.band) * M.ledgeSlope);
    if (gw > M.topAfter) terr += (gw - M.topAfter) * M.topSlope;
    return lerp(steep, terr, rocky) + fbm(x * 0.15, z * 0.15, s + 7, 2) * 0.6 * smoothstep(0, 4, g);
  }

  // 境目の物を置く（決まった乱数。境目の線から band m の帯。拠点・岩屋・見晴らしの大岩・印・川の近くには置かない）
  // 戻り値: props（描く物の表）、blocked（ふさがれて立てない枡）、slow（藪で歩きが遅くなる枡）
  function placeBoundaryProps(c) {
    const { L, W, H, height, water, kind, seed, eastLineX, westLineX, riverX, riverHalf, shelter } = c;
    const C = L.props, props = [];
    const blocked = new Uint8Array(W * H), slow = new Uint8Array(W * H);
    if (!C) return { props, blocked, slow };
    const zMin = Math.ceil(L.plunge.z + L.plunge.rz + 10), zMax = Math.floor(L.canyon.zStart - 6);
    const rnd = (k, j) => hash2(k, j, seed + 211);
    const range = (r, t) => lerp(r[0], r[1], t);
    const okAt = (x, z, clear) => {
      const xi = Math.round(x), zi = Math.round(z);
      if (xi < 2 || zi < 2 || xi >= W - 2 || zi >= H - 2) return false;
      const i = zi * W + xi;
      if (kind[i] !== KIND.FOREST || water[i] !== NO_WATER) return false;
      if (Math.abs(xi - riverX[zi]) < riverHalf[zi] + 10) return false;
      if (Math.hypot(x - L.camp.x, z - L.camp.z) < L.camp.radius + 20) return false;
      if (Math.hypot(x - L.lookoutRock.x, z - L.lookoutRock.z) < 16) return false;
      if (shelter && Math.hypot(x - (shelter.x0 + 2), z - shelter.z) < 13) return false;
      if (L.overlook && Math.hypot(x - L.overlook.x, z - L.overlook.z) < L.overlook.topRadius + 14) return false;
      for (const m of L.markers) if (Math.hypot(x - m.x, z - m.z) < 9) return false;
      for (const p of props) if (Math.hypot(x - p.x, z - p.z) < clear + p.clear) return false;
      return true;
    };
    // side: 1 = 東の森（線の西側へ band）、-1 = 西岸の森（線の東側へ band）
    const spot = (k, side) => {
      const z = lerp(zMin, zMax, rnd(k, 1)), zi = Math.round(z);
      const d = range(C.band, rnd(k, 2));
      const x = side > 0 ? eastLineX[zi] - d : westLineX[zi] + d;
      return { x, z };
    };
    const mark = (arr, x, z) => { const xi = Math.round(x), zi = Math.round(z); if (xi >= 0 && zi >= 0 && xi < W && zi < H) arr[zi * W + xi] = 1; };
    const groundAt = (x, z) => height[clamp(Math.round(z), 0, H - 1) * W + clamp(Math.round(x), 0, W - 1)];
    let k = 0;
    const place = (count, side, clear, make) => {
      let n = 0;
      for (let tries = 0; tries < 1500 && n < count; tries++, k++) {
        const s = spot(k, side);
        if (!okAt(s.x, s.z, clear)) continue;
        const pr = make(s.x, s.z, k);
        pr.clear = clear; pr.side = side;
        props.push(pr); n++;
      }
    };
    // 巨木（幹の周りはふさがる）
    const makeTree = (x, z, kk) => {
      const T = C.tree;
      const pr = { type: "tree", x, z, y: groundAt(x, z), trunkR: range(T.trunkR, rnd(kk, 3)), height: range(T.height, rnd(kk, 4)), canopyR: range(T.canopyR, rnd(kk, 5)) };
      const rr = pr.trunkR + 0.5;
      for (let zz = Math.floor(z - rr); zz <= Math.ceil(z + rr); zz++) for (let xx = Math.floor(x - rr); xx <= Math.ceil(x + rr); xx++) if (Math.hypot(xx - x, zz - z) <= rr) mark(blocked, xx, zz);
      return pr;
    };
    // 倒木と根返り（境目に沿う向きに倒れる。根の板が立ち上がる）
    const makeLog = (x, z, kk) => {
      const G = C.log;
      const len = range(G.length, rnd(kk, 3)), r = range(G.radius, rnd(kk, 4)), rp = range(G.rootPlateR, rnd(kk, 5));
      const ang = Math.PI * 0.5 + (rnd(kk, 6) - 0.5) * 0.9; // ほぼ南北（境目に沿う）
      const dx = Math.cos(ang), dz = Math.sin(ang);
      const pr = { type: "log", x, z, y: groundAt(x, z), len, r, rp, dx, dz };
      for (let t = -len * 0.5; t <= len * 0.5; t += 0.5) {
        const px = x + dx * t, pz = z + dz * t;
        for (let a = -(r + 0.4); a <= r + 0.4; a += 0.5) mark(blocked, px - dz * a, pz + dx * a);
      }
      // 根の板（倒木の根元の端。軸に直角な円盤）
      const bx = x - dx * len * 0.5, bz = z - dz * len * 0.5;
      for (let a = -rp; a <= rp; a += 0.5) for (let b = -0.6; b <= 0.6; b += 0.5) mark(blocked, bx - dz * a - dx * b, bz + dx * a - dz * b);
      return pr;
    };
    // 藪（笹藪かシダ。中心は通れず、外の輪は歩きが遅くなる）
    const makeThicket = (kindName) => (x, z, kk) => {
      const Tk = C.thicket;
      const rx = range(Tk.rx, rnd(kk, 3)), rz = range(Tk.rz, rnd(kk, 4)), ang = rnd(kk, 5) * Math.PI;
      const ca = Math.cos(ang), sa = Math.sin(ang);
      const pr = { type: kindName, x, z, y: groundAt(x, z), rx, rz, ca, sa };
      const R = Math.max(rx, rz) + 1;
      for (let zz = Math.floor(z - R); zz <= Math.ceil(z + R); zz++) for (let xx = Math.floor(x - R); xx <= Math.ceil(x + R); xx++) {
        if (xx < 0 || zz < 0 || xx >= W || zz >= H) continue;
        const i = zz * W + xx;
        if (water[i] !== NO_WATER || kind[i] === KIND.CAMP) continue;
        const u = (xx - x) * ca + (zz - z) * sa, w = -(xx - x) * sa + (zz - z) * ca;
        const q = Math.hypot(u / rx, w / rz);
        if (q < Tk.core) blocked[i] = 1; else if (q < 1) slow[i] = 1;
      }
      return pr;
    };
    // 巨岩の重なり（高さの絵に岩の塊を重ねる。登れない）
    const makeRockPile = (x, z, kk) => {
      const Rp = C.rockPile;
      const n = Math.round(range(Rp.count, rnd(kk, 3)));
      const rocks = [];
      for (let j = 0; j < n; j++) {
        const a = rnd(kk * 7 + j, 11) * Math.PI * 2, dd = rnd(kk * 7 + j, 12) * Rp.spread;
        const rx = x + Math.cos(a) * dd, rz = z + Math.sin(a) * dd * 1.4;
        const r = range(Rp.r, rnd(kk * 7 + j, 13)), h = range(Rp.h, rnd(kk * 7 + j, 14));
        const base = groundAt(rx, rz);
        rocks.push({ x: rx, z: rz, r, h });
        for (let zz = Math.floor(rz - r - 1); zz <= Math.ceil(rz + r + 1); zz++) for (let xx = Math.floor(rx - r - 1); xx <= Math.ceil(rx + r + 1); xx++) {
          if (xx < 0 || zz < 0 || xx >= W || zz >= H) continue;
          const i = zz * W + xx;
          if (water[i] !== NO_WATER || kind[i] === KIND.CAMP) continue;
          const dist = Math.hypot(xx - rx, zz - rz);
          if (dist > r) continue;
          const hb = base + h * Math.pow(1 - Math.pow(dist / r, 2.2), 0.55) + fbm(xx * 0.5, zz * 0.5, seed + 223, 2) * 0.35;
          if (hb > height[i]) { height[i] = hb; kind[i] = KIND.ROCK; }
          blocked[i] = 1;
        }
      }
      return { type: "rockPile", x, z, y: groundAt(x, z), rocks };
    };
    // 東の森の奥: 巨木 → 倒木と根返り → 笹藪
    // （間隔は、物の中心どうしの「clear の和」より近づけない。巨木 6、倒木 5、藪 4、岩 7）
    place(C.east.giantTrees, 1, 6, makeTree);
    place(C.east.logs, 1, 5, makeLog);
    place(C.east.sasa, 1, 4, makeThicket("sasa"));
    // 西岸の森の奥: 巨岩の重なり → シダの藪 → 巨木を少し
    place(C.west.rockPiles, -1, 7, makeRockPile);
    place(C.west.ferns, -1, 4, makeThicket("fern"));
    place(C.west.giantTrees, -1, 6, makeTree);
    return { props, blocked, slow };
  }

  // 川の中の大岩を散らす（決まった乱数。段の渓流の水の中。浅く渡れる所と落ちる面は避ける。水面から頭を出す所は岩にする）。置いた物の値の列を返す
  function scatterChannelRocks(L, W, H, height, water, kind, seed, riverX, riverHalf, riverSurf) {
    const R = L.channelRocks, S = L.stepStream;
    if (!R || !S) return [];
    const crossingZ = S.steps.filter(st => st[2]).map(st => st[0]);
    const list = [];
    for (let k = 0; k < R.tries && list.length < R.count; k++) {
      const z = Math.floor(lerp(S.from + 4, H - 4, hash2(k, 11, seed + 91)));
      const hw = riverHalf[z];
      const x = Math.round(riverX[z] + (hash2(k, 12, seed + 91) * 2 - 1) * hw * 0.85);
      if (x < 1 || x >= W - 1) continue;
      const i = z * W + x;
      if (kind[i] !== KIND.WATER) continue;
      if (crossingZ.some(cz => z > cz - 7 && z < cz + 1)) continue; // 浅く渡れる所は空ける
      if (S.canyonPool && z >= S.canyonPool.from - 2) continue; // 峡谷の深い淵は空ける
      let nearFalls = false;
      for (let a = -2; a <= 2 && !nearFalls; a++) for (let b = -2; b <= 2 && !nearFalls; b++) { const xx = x + b, zz = z + a; if (xx >= 0 && zz >= 0 && xx < W && zz < H && kind[zz * W + xx] === KIND.FALLS) nearFalls = true; }
      if (nearFalls) continue;
      const r = lerp(R.minR, R.maxR, hash2(k, 13, seed + 91));
      if (list.some(o => Math.hypot(o.x - x, o.z - z) < R.spacing + Math.max(r, o.radius))) continue;
      const top = lerp(R.minTop, R.maxTop, hash2(k, 14, seed + 91));
      const surf = water[i];
      for (let zz = Math.floor(z - r - 1); zz <= Math.ceil(z + r + 1); zz++) for (let xx = Math.floor(x - r - 1); xx <= Math.ceil(x + r + 1); xx++) {
        if (xx < 0 || zz < 0 || xx >= W || zz >= H) continue;
        const j = zz * W + xx;
        if (kind[j] === KIND.FALLS) continue;
        const d = Math.hypot(xx - x, zz - z);
        if (d > r) continue;
        const hb = surf + top * Math.pow(1 - Math.pow(d / r, 2), 0.6) + fbm(xx * 0.7, zz * 0.7, seed + 93, 2) * 0.12;
        if (water[j] !== NO_WATER && hb > water[j]) { height[j] = hb; water[j] = NO_WATER; kind[j] = KIND.ROCK; }
        else if (hb > height[j]) height[j] = Math.min(hb, water[j] !== NO_WATER ? water[j] - 0.05 : hb);
      }
      list.push({ x, z, radius: r, top, surface: surf });
    }
    return list;
  }

  // 森の大岩を散らす（決まった乱数。川岸・拠点・見晴らしの大岩の近くには置かない）。置いた物の値の列を返す
  function scatterBoulders(L, W, H, height, water, kind, seed, riverX, riverHalf) {
    const B = L.boulders; if (!B) return [];
    const placedList = [];
    let placed = 0;
    for (let k = 0; k < B.tries && placed < B.count; k++) {
      const x = Math.floor(hash2(k, 1, seed + 71) * W), z = Math.floor(hash2(k, 2, seed + 71) * H);
      const i = z * W + x;
      if (kind[i] !== KIND.FOREST) continue;
      if (Math.abs(x - riverX[z]) < riverHalf[z] + 9) continue;
      if (Math.hypot(x - L.camp.x, z - L.camp.z) < L.camp.radius + 16) continue;
      if (Math.hypot(x - L.lookoutRock.x, z - L.lookoutRock.z) < 18) continue;
      const r = lerp(B.minR, B.maxR, hash2(k, 3, seed + 71));
      const top = lerp(B.minH, B.maxH, hash2(k, 4, seed + 71));
      const ang = hash2(k, 5, seed + 71) * Math.PI, ca = Math.cos(ang), sa = Math.sin(ang);
      const base = height[i];
      for (let zz = Math.floor(z - r - 1); zz <= Math.ceil(z + r + 1); zz++) for (let xx = Math.floor(x - r - 1); xx <= Math.ceil(x + r + 1); xx++) {
        if (xx < 0 || zz < 0 || xx >= W || zz >= H) continue;
        const j = zz * W + xx;
        if (water[j] !== NO_WATER || kind[j] === KIND.CAMP) continue;
        const u = (xx - x) * ca + (zz - z) * sa, w = -(xx - x) * sa + (zz - z) * ca;
        const d = Math.hypot(u, w * 1.4); // 少し細長い
        if (d > r) continue;
        const hb = base + top * Math.pow(1 - Math.pow(d / r, 2.5), 0.6) + fbm(xx * 0.5, zz * 0.5, seed + 73, 2) * 0.3;
        if (hb > height[j]) { height[j] = hb; kind[j] = KIND.ROCK; }
      }
      placedList.push({ x, z, radius: r, top, angle: ang, stretch: 1.4, base });
      placed++;
    }
    return placedList;
  }

  // 段々の流れの、z の所の水面（段の下の水面）と、その段の始まりの z
  function cascadeSurface(C, z) {
    let surf = C.steps[0][1], from = C.steps[0][0], prev = surf;
    for (const st of C.steps) if (z >= st[0]) { prev = surf; surf = st[1]; from = st[0]; }
    return { surf, from, prev };
  }
  // 滝の落ちる所（泡と音の位置）。二股の滝は大きく、段々の落ち込みは小さい
  function fallsImpacts(L) {
    const P = L.plunge, C = P.cascade, out = [];
    for (const c of P.chutes) out.push({ x: c.x, z: P.lipZ + 3.5, y: (P.topSurf + P.surf) * 0.5, r: 7, big: true });
    for (let k = 1; k < C.steps.length; k++) {
      const z = C.steps[k][0];
      const t = smoothstep(C.basinStart, P.lipZ - 1, z);
      out.push({ x: lerp(sampleLineX(C.line, z), C.basinX, t), z: z + 1.5, y: C.steps[k][1] + 0.8, r: 3, big: false });
    }
    return out;
  }

  // 滝つぼの池の縁の、角度 theta（楕円の正規化した座標での角度）での広がり（1 で元の楕円）
  function plungeEdge(P, theta) {
    const S = P.shape;
    if (!S) return 1;
    const north = Math.max(0, -Math.sin(theta));   // 1: 北（滝の側）
    const keep = 1 - north * north;                 // 北ほど出入りを小さく
    let r = 1;
    for (const h of S.harmonics) r += h.amp * Math.cos(h.k * theta + h.phase) * keep;
    for (const f of S.features) {
      let d = Math.abs(theta - f.angle); d = Math.min(d, Math.PI * 2 - d);
      r += f.amp * Math.exp(-0.5 * (d / f.width) * (d / f.width)) * keep;
    }
    return r;
  }
  // 点 (x, z) の、池の形に対する位置。q < 1 が池の中、e は縁からの外への距離（m。揺らぎを除く）
  function plungeQ(P, x, z) {
    const ux = (x - P.x) / P.rx, uz = (z - P.z) / P.rz;
    const rho = Math.hypot(ux, uz), edge = plungeEdge(P, Math.atan2(uz, ux));
    return { q: rho / edge, e: (rho - edge) * Math.min(P.rx, P.rz), edge };
  }

  // 滝と滝つぼを彫る（buildValley の中から呼ぶ）
  function carvePlunge(L, W, H, height, water, kind, seed) {
    const P = L.plunge, C = P.cascade, R = P.rock;
    const minR = Math.min(P.rx, P.rz);
    // (1) 池・南東の浜・谷の頭（滝の奥は見上げる苔の岩壁から山へ、池の脇は山の斜面、森の北の端も山の斜面で上る）
    const M = L.mountain;
    const z1 = Math.min(H - 1, Math.ceil(P.z + P.rz + P.beach + 12));
    for (let z = 0; z <= z1; z++) for (let x = 0; x < W; x++) {
      const i = z * W + x;
      const n1 = fbm(x * 0.06, z * 0.06, seed + 31, 3), n2 = fbm(x * 0.2, z * 0.2, seed + 37, 2);
      const pq = plungeQ(P, x, z);
      const q = pq.q;
      const e = pq.e + n1 * 1.2;                // 池の縁からの外への距離（m）。縁は少し揺らす
      // 池の西の脇は北の方だけ岩の斜面にし、南西は浜にする（2026-11-17: 滝を正面から見上げられる所。西岸の森から歩いて来られる）
      const sideW = smoothstep(P.z + P.rz * 0.3, P.z, z); // 池の西の脇の重み（南へ行くと 0）
      const westOfPool = x < P.x - P.rx * 0.4;
      const wallSide = (z < P.z) || (westOfPool && z < P.z + P.rz * 0.3);
      const outlet = !wallSide && kind[i] === KIND.WATER; // 池の南の出口の川は残す（浜でふさがない）
      if (outlet && e >= 0) continue;
      if (e < 0) {
        const t = Math.max(0, 1 - q * q);
        // 滝の落ちる所の下は深く掘れている
        const dImp = Math.min(...P.chutes.map(c => Math.hypot(x - c.x, z - (P.lipZ + 3.5))));
        const bed = P.surf - 0.08 - (P.depth - 0.08) * Math.pow(t, 0.55) - 0.8 * smoothstep(9, 0, dImp) + n2 * 0.15;
        // 池の南半分で出口の川と重なる所は、深い方の底を取る（池の浅い縁が出口の敷居にならないように）
        height[i] = (z > P.z && kind[i] === KIND.WATER) ? Math.min(height[i], bed) : bed;
        water[i] = P.surf; kind[i] = KIND.WATER;
        continue;
      }
      if (!wallSide && e < P.beach) {
        height[i] = P.surf + 0.05 + (e / P.beach) * 0.9 + n2 * 0.1;
        water[i] = NO_WATER; kind[i] = KIND.GRAVEL;
        continue;
      }
      if (!wallSide && e < P.beach + 8 && water[i] === NO_WATER) {
        const t = smoothstep(P.beach, P.beach + 8, e);
        height[i] = lerp(P.surf + 0.95, Math.max(height[i], P.surf + 0.95), t);
      }
      let hNew = height[i], kNew = kind[i];
      if (wallSide) {
        // 滝の奥（behind = 1）: 池の縁から 3 m で滝の口より高い岩壁まで立ち上がり（見上げる）、その先は山の斜面
        // 池の脇（behind = 0）: 池の縁から山の斜面（段々の岩場か急斜面）。脇の斜面は池から離れると消え、森の山の斜面に任せる
        const behind = smoothstep(P.z + 2, P.z - P.rz * 0.5, z) * smoothstep(P.rx * 1.6, P.rx * 0.6, Math.abs(x - P.x));
        const sheer = (P.wallTop - P.surf - 0.3) * smoothstep(0.5, 3.0, e) + mountainRise(M, e - 6, z, x, seed + 93);
        const side = mountainRise(M, e - 1.0, z, x, seed + 89) * smoothstep(P.wallReach + 10, P.wallReach, e) * (z < P.z ? 1 : sideW);
        const hc = P.surf + 0.3 + lerp(side, sheer, behind) + n1 * 1.2 * smoothstep(0, 4, e);
        if (hc > hNew) { hNew = hc; kNew = e < 6 ? KIND.MOSS : KIND.STEEP; }
      }
      // 谷の頭の線（池より東と西の森の北の端）。その北は山の斜面で上る
      if (Math.abs(x - P.x) > P.rx * 0.5) {
        const headZ = P.z - 2 + 7 * fbm(x * 0.04, 2.2, seed + 91, 2);
        const gH = headZ - z;
        if (gH > -M.foot) {
          const hh = height[i] + mountainRise(M, gH, x, z, seed + 95);
          if (hh > hNew) { hNew = hh; if (gH > 0) kNew = KIND.STEEP; }
        }
      }
      if (hNew > height[i] + 0.001) { height[i] = hNew; water[i] = NO_WATER; kind[i] = kNew; }
    }
    // (1b) 入り江の苔の小さな岩の島（水鳥が乗れる。歩いては行けない）
    if (P.shape && P.shape.islet) {
      const Is = P.shape.islet, ix = P.x + Is.dx, iz = P.z + Is.dz;
      for (let z = Math.floor(iz - Is.r - 1); z <= Math.ceil(iz + Is.r + 1); z++) for (let x = Math.floor(ix - Is.r - 1); x <= Math.ceil(ix + Is.r + 1); x++) {
        const i = z * W + x, d = Math.hypot(x - ix, (z - iz) * 1.2);
        if (d > Is.r || water[i] === NO_WATER) continue;
        height[i] = P.surf + Is.h * Math.pow(1 - (d / Is.r) * (d / Is.r), 0.5) + fbm(x * 0.7, z * 0.7, seed + 47, 2) * 0.1;
        if (height[i] > P.surf) { water[i] = NO_WATER; kind[i] = KIND.MOSS; }
      }
    }
    // (2) 段々の流れ（岩の切れ込み。段ごとに小さな落ち込みと、その下の小さな淵）と、二股の前の溜まり
    for (let z = 0; z < P.lipZ; z++) {
      const t = smoothstep(C.basinStart, P.lipZ - 1, z);
      const cx = lerp(sampleLineX(C.line, z), C.basinX, t);
      const hw = lerp(C.half, C.basinHalf, t);
      const cs = cascadeSurface(C, z);
      const stepRow = cs.from > 0 && z === cs.from;
      const below = z - cs.from;
      for (let x = Math.floor(cx - hw - 7); x <= Math.ceil(cx + hw + 7); x++) {
        if (x < 0 || x >= W) continue;
        const i = z * W + x, dx = Math.abs(x - cx);
        const n2 = fbm(x * 0.25, z * 0.25, seed + 41, 2);
        if (dx <= hw) {
          if (stepRow) { height[i] = (cs.prev + cs.surf) * 0.5 - 0.3; water[i] = height[i] + 0.3; kind[i] = KIND.FALLS; }
          else {
            const poolBoost = cs.from > 0 ? smoothstep(4, 0, below) : 0; // 落ち込みの下は少し深い
            const dep = t > 0.5 ? 1.0 : 0.5 + 0.8 * poolBoost;
            height[i] = cs.surf - dep * (1 - 0.4 * (dx / hw) * (dx / hw)) + n2 * 0.08;
            water[i] = cs.surf; kind[i] = KIND.WATER;
          }
        } else if (dx <= hw + 2.5) {
          height[i] = cs.surf + 0.6 + (dx - hw) * 2.4 + n2 * 0.3; water[i] = NO_WATER; kind[i] = KIND.MOSS; // 苔の岩の棚
        } else {
          height[i] = Math.max(height[i] < cs.surf + 6 ? 0 : height[i], cs.surf + 9 + n2 * 1.5); water[i] = NO_WATER;
          kind[i] = dx <= hw + 7 ? KIND.MOSS : KIND.CLIFF; // 切れ込みの壁
        }
      }
    }
    // (3) 二股の間の苔むした大岩（溜まりから頭を出し、二股の口の後ろで池へ落ちる前の面を持つ）
    for (let z = R.zStart; z <= R.frontZ + 2; z++) for (let x = Math.floor(R.x - R.half - 2); x <= Math.ceil(R.x + R.half + 2); x++) {
      const i = z * W + x, dx = Math.abs(x - R.x);
      if (dx > R.half + 1.5) continue;
      let h0 = R.top;
      if (z < R.zStart + 2) h0 = lerp(P.topSurf - 0.2, R.top, smoothstep(R.zStart, R.zStart + 2, z));
      if (z > P.lipZ) h0 = lerp(R.top, P.surf - 1.0, smoothstep(P.lipZ, R.frontZ, z));
      const n2 = fbm(x * 0.3, z * 0.3, seed + 43, 2);
      const hr = (dx <= R.half ? h0 - 1.6 * Math.pow(dx / R.half, 4) : lerp(h0 - 1.6, P.surf - 2.0, (dx - R.half) / 1.5)) + n2 * 0.25;
      const wl = water[i];
      if (wl !== NO_WATER && hr < wl) { height[i] = Math.max(height[i], Math.min(hr, wl - 0.1)); continue; }
      height[i] = hr; water[i] = NO_WATER; kind[i] = KIND.MOSS;
    }
    // (4) 二股の滝の面（口から滝つぼの水面へ落ちる 3 行）
    for (const c of P.chutes) for (let z = P.lipZ; z <= P.lipZ + 2; z++) for (let x = Math.floor(c.x - c.half); x <= Math.ceil(c.x + c.half); x++) {
      const i = z * W + x;
      const t = (z - P.lipZ + 1) / 3;
      height[i] = lerp(P.topSurf - 0.5, P.surf - 2.5, t);
      water[i] = height[i] + 0.3; kind[i] = KIND.FALLS;
    }
  }

  function computeSlope(height, W, H, cell) {
    const slope = new Float32Array(W * H);
    for (let z = 0; z < H; z++) {
      for (let x = 0; x < W; x++) {
        const xl = Math.max(x - 1, 0), xr = Math.min(x + 1, W - 1), zu = Math.max(z - 1, 0), zd = Math.min(z + 1, H - 1);
        const dx = (height[z * W + xr] - height[z * W + xl]) / ((xr - xl) * cell);
        const dz = (height[zd * W + x] - height[zu * W + x]) / ((zd - zu) * cell);
        slope[z * W + x] = Math.hypot(dx, dz);
      }
    }
    return slope;
  }

  // 歩ける範囲: 傾き・水深で立てる枡のうち、拠点から歩いて届く所（隣との段差も傾きの限度まで）
  function computeWalkable(v) {
    const { W, H, height, water, slope } = v;
    const L = v.layout;
    const maxS = Math.tan(L.walk.maxSlopeDeg * Math.PI / 180);
    const standable = new Uint8Array(W * H);
    for (let i = 0; i < W * H; i++) {
      const depth = water[i] === NO_WATER ? 0 : water[i] - height[i];
      standable[i] = (slope[i] <= maxS && depth <= L.walk.maxWaterDepth && v.kind[i] !== KIND.FALLS && !(v.blocked && v.blocked[i])) ? 1 : 0; // 境目の物がふさぐ所は立てない
    }
    const walk = new Uint8Array(W * H);
    const start = L.camp.z * W + L.camp.x;
    if (!standable[start]) return walk;
    const stack = [start];
    walk[start] = 1;
    while (stack.length) {
      const i = stack.pop();
      const x = i % W, z = (i / W) | 0;
      for (let dz = -1; dz <= 1; dz++) for (let dx = -1; dx <= 1; dx++) {
        if (!dx && !dz) continue;
        const nx = x + dx, nz = z + dz;
        if (nx < 0 || nz < 0 || nx >= W || nz >= H) continue;
        const j = nz * W + nx;
        if (walk[j] || !standable[j]) continue;
        const dist = Math.hypot(dx, dz) * v.cell;
        if (Math.abs(height[j] - height[i]) > maxS * dist + 0.05) continue;
        walk[j] = 1; stack.push(j);
      }
    }
    return walk;
  }

  // 拠点からの歩く距離（8 方向。m）
  function walkDistances(v) {
    const { W, H, walk } = v;
    const dist = new Float64Array(W * H).fill(Infinity); // float32 だと丸めで同じ枡を何度も積み直して終わらない
    const start = v.layout.camp.z * W + v.layout.camp.x;
    dist[start] = 0;
    // 小さな二分ヒープ
    const heap = [[0, start]];
    const push = (e) => { heap.push(e); let c = heap.length - 1; while (c > 0) { const p = (c - 1) >> 1; if (heap[p][0] <= heap[c][0]) break; [heap[p], heap[c]] = [heap[c], heap[p]]; c = p; } };
    const pop = () => { const top = heap[0], last = heap.pop(); if (heap.length) { heap[0] = last; let p = 0; for (;;) { const l = 2 * p + 1, r = l + 1; let m = p; if (l < heap.length && heap[l][0] < heap[m][0]) m = l; if (r < heap.length && heap[r][0] < heap[m][0]) m = r; if (m === p) break; [heap[p], heap[m]] = [heap[m], heap[p]]; p = m; } } return top; };
    while (heap.length) {
      const [d, i] = pop();
      if (d > dist[i]) continue;
      const x = i % W, z = (i / W) | 0;
      for (let dz = -1; dz <= 1; dz++) for (let dx = -1; dx <= 1; dx++) {
        if (!dx && !dz) continue;
        const nx = x + dx, nz = z + dz;
        if (nx < 0 || nz < 0 || nx >= W || nz >= H) continue;
        const j = nz * W + nx;
        if (!walk[j]) continue;
        const nd = d + Math.hypot(dx, dz) * v.cell;
        if (nd < dist[j]) { dist[j] = nd; push([nd, j]); }
      }
    }
    return dist;
  }

  // 数で見る（試しと画面の表に使う）
  function measure(v) {
    const { W, H, walk, height, water, kind } = v;
    const L = v.layout;
    let count = 0, minX = W, maxX = 0, minZ = H, maxZ = 0, leak = 0, westReach = 0;
    for (let z = 0; z < H; z++) for (let x = 0; x < W; x++) {
      const i = z * W + x;
      if (!walk[i]) continue;
      count++;
      if (x < minX) minX = x; if (x > maxX) maxX = x; if (z < minZ) minZ = z; if (z > maxZ) maxZ = z;
      if (x === 0 || z === 0 || x === W - 1 || z === H - 1) leak++;
      if (x < v.riverX[z] - v.riverHalf[z] - 0.5) westReach++;
    }
    const dist = walkDistances(v);
    let farthest = 0;
    for (let i = 0; i < W * H; i++) if (walk[i] && dist[i] > farthest) farthest = dist[i];
    // 拠点から、北の端（滝つぼの岸）と南の端（峡谷の手前）まで
    let toNorth = Infinity, toSouth = Infinity;
    for (let x = 0; x < W; x++) { const iN = minZ * W + x; if (walk[iN]) toNorth = Math.min(toNorth, dist[iN]); const iS = maxZ * W + x; if (walk[iS]) toSouth = Math.min(toSouth, dist[iS]); }
    // 拠点の平らさ
    let campMaxSlope = 0;
    for (let z = L.camp.z - 6; z <= L.camp.z + 6; z++) for (let x = L.camp.x - 6; x <= L.camp.x + 6; x++) {
      if (Math.hypot(x - L.camp.x, z - L.camp.z) > 6) continue;
      campMaxSlope = Math.max(campMaxSlope, v.slope[z * W + x]);
    }
    // 深い所（滝つぼ、峡谷の淵）
    const depthAt = (x, z) => { const i = z * W + x; return water[i] === NO_WATER ? 0 : water[i] - height[i]; };
    const P = L.plunge;
    const plungeDepth = depthAt(P.x, P.z);
    const fallsDrop = P.topSurf - P.surf;                 // 二股の滝の落差
    const totalDrop = P.cascade.steps[0][1] - P.surf;     // 段々の流れの上から滝つぼまで
    const stepCount = P.cascade.steps.length - 1;
    let mossRock = 0;
    // 見晴らしの丘: 高さ（川の水面から）、歩いて行けるか、頂上から見える川の枡の数（目の高さ 1.6 m から地形で遮られないか）
    let overlookRise = 0, overlookReach = false, overlookSeesWater = 0;
    if (v.overlook) {
      const o = v.overlook;
      overlookRise = o.y - v.riverSurf[o.z];
      overlookReach = walk[o.z * W + o.x] === 1;
      const ey = o.y + 1.6;
      for (let z = 0; z < H; z += 2) for (let x = 0; x < W; x += 2) {
        const i = z * W + x;
        if (water[i] === NO_WATER) continue;
        const d = Math.hypot(x - o.x, z - o.z), steps = Math.ceil(d);
        let seen = true;
        for (let t = 1; t < steps; t++) {
          const fx = o.x + (x - o.x) * t / steps, fz = o.z + (z - o.z) * t / steps;
          const yl = ey + (water[i] - ey) * t / steps;
          if (height[Math.round(fz) * W + Math.round(fx)] > yl + 0.2) { seen = false; break; }
        }
        if (seen) overlookSeesWater++;
      }
    }
    const propCount = {};
    for (const pr of (v.props || [])) propCount[pr.type] = (propCount[pr.type] || 0) + 1;
    let slowCells = 0;
    if (v.slow) for (let i = 0; i < W * H; i++) if (v.slow[i] && walk[i]) slowCells++;
    const sh = v.shelter;
    const shelterReach = sh ? walk[sh.z * W + Math.round(sh.x0 + sh.depth * 0.5)] === 1 : false;
    let shelterSlope = 0;
    if (sh) for (let z = sh.z - 1; z <= sh.z + 1; z++) for (let x = Math.round(sh.x0); x <= Math.round(sh.x0 + sh.depth - 2); x++) shelterSlope = Math.max(shelterSlope, v.slope[z * W + x]); // 床の内側（奥の岩の面を除く）
    for (let z = P.rock.zStart; z <= P.rock.frontZ; z++) for (let x = Math.floor(P.rock.x - P.rock.half); x <= Math.ceil(P.rock.x + P.rock.half); x++) if (kind[z * W + x] === KIND.MOSS) mossRock++;
    // 滝つぼの浜で歩ける枡（池の南東の縁から 8 m）
    let beachWalk = 0, poolArea = 0;
    for (let z = 0; z < H; z++) for (let x = 0; x < W; x++) {
      const i = z * W + x, pq = plungeQ(P, x, z);
      if (pq.q < 1 && water[i] !== NO_WATER) poolArea++;
      if (pq.q >= 1 && pq.e < P.beach && walk[i] && z >= P.z - 4) beachWalk++;
    }
    // 池の縁の形: 入り江と岬の角度で、池の中心から岸までの距離を、元の楕円の半径と比べる（入り江は > 1、岬は < 1）
    const poolFeatures = [];
    if (P.shape) {
      const Is = P.shape.islet;
      for (const f of P.shape.features) {
        const dx = Math.cos(f.angle) * P.rx, dz = Math.sin(f.angle) * P.rz, len = Math.hypot(dx, dz);
        let r = 0;
        for (; r < 60; r += 0.25) {
          const x = P.x + dx / len * r, z = P.z + dz / len * r;
          if (Is && Math.hypot(x - (P.x + Is.dx), z - (P.z + Is.dz)) < Is.r + 0.8) continue; // 島は越えて測る
          if (water[Math.round(z) * W + Math.round(x)] === NO_WATER) break;
        }
        poolFeatures.push({ name: f.name, sign: Math.sign(f.amp), ratio: r / len });
      }
    }
    let isletCells = 0;
    if (P.shape && P.shape.islet) {
      const ix = Math.round(P.x + P.shape.islet.dx), iz = Math.round(P.z + P.shape.islet.dz);
      for (let z = iz - 3; z <= iz + 3; z++) for (let x = ix - 3; x <= ix + 3; x++) if (kind[z * W + x] === KIND.MOSS) isletCells++;
    }
    const canyonDepth = depthAt(Math.round(v.riverX[330]), 330);
    // 浅瀬で川を渡れるか（西の河原へ届くか）
    const sp = L.walk.speed;
    let cliffCells = 0;
    for (let i = 0; i < W * H; i++) if (kind[i] === KIND.CLIFF) cliffCells++;
    return {
      walkArea: count, spanX: maxX - minX + 1, spanZ: maxZ - minZ + 1, minZ, maxZ, minX, maxX,
      leakCells: leak, westReachCells: westReach,
      farthestM: farthest, farthestMin: farthest / sp / 60,
      endToEndMin: (isFinite(toNorth) && isFinite(toSouth)) ? (toNorth + toSouth) / sp / 60 : NaN,
      toNorthMin: toNorth / sp / 60, toSouthMin: toSouth / sp / 60,
      campMaxSlopeDeg: Math.atan(campMaxSlope) * 180 / Math.PI,
      plungeDepth, canyonDepth, cliffCells, fallsDrop, totalDrop, stepCount, mossRock, poolArea, beachWalk, poolFeatures, isletCells, shelterReach, propCount, slowCells,
      overlookRise, overlookReach, overlookSeesWater, shelterSlopeDeg: Math.atan(shelterSlope) * 180 / Math.PI,
    };
  }

  // ---- V2: 川の流れを焼く ----
  // 浅水の計算（水の柱を隣と管でつなぐ形）。滝つぼと沢の上流で水を入れ、南の端（峡谷）から出す。
  // V1 の水面から始めて、落ち着くまで回し、終わりの間の流れを平均して焼く。
  const FLOW_DEFAULTS = {
    dt: 0.1,             // 1 歩の時間（s。0.05 と結果が同じで速い）
    steps: 6000,         // 歩の数（600 s。出る水と入る水が釣り合うまで。大きい滝つぼの池は落ち着くのに長くかかる）
    averageSteps: 400,   // 終わりの何歩を平均するか
    gravity: 9.81,
    roughness: 0.08,     // 底の粗さ（マニングの n の考え方。石の多い渓流。瀬 約 2.3 m/s、淵 約 0.2 m/s になる。推測）
    inflowMain: 3.0,     // 滝から入る水（m³/s。推測）
    inflowStream: 0.06,  // 沢から入る水（m³/s。推測）
    wetDepth: 0.02,      // これより深ければ濡れている（m）
  };

  // 少しずつ回せる形（画面で進みを出すため）。step(n) で n 歩進め、終わったら finish() で焼く
  function createFlowBaker(v, opts) {
    const o = Object.assign({}, FLOW_DEFAULTS, opts || {});
    const { W, H, height, water, kind } = v;
    const N = W * H, g = o.gravity, dt = o.dt;
    const d = new Float32Array(N);
    for (let i = 0; i < N; i++) if (water[i] !== NO_WATER && kind[i] !== KIND.FALLS) d[i] = Math.max(0, water[i] - height[i]);
    const fL = new Float32Array(N), fR = new Float32Array(N), fU = new Float32Array(N), fD = new Float32Array(N);
    const src = new Float32Array(N);
    // 川の水は段々の流れの上の端（北の端）から入る
    const poolCells = [];
    for (let z = 0; z <= 2; z++) for (let x = 0; x < W; x++) if (kind[z * W + x] === KIND.WATER) poolCells.push(z * W + x);
    for (const i of poolCells) src[i] += o.inflowMain / poolCells.length;
    // 沢の上流の端（沢があるときだけ）
    let streamIn = 0;
    if (v.layout.stream) {
      const sl = v.layout.stream.line, up = sl[sl.length - 1];
      const streamCells = [];
      for (let z = up[0] - 2; z <= up[0] + 2; z++) for (let x = up[1] - 2; x <= up[1] + 2; x++) {
        if (x < 0 || z < 0 || x >= W || z >= H) continue;
        if (kind[z * W + x] === KIND.STREAM) streamCells.push(z * W + x);
      }
      for (const i of streamCells) src[i] += o.inflowStream / Math.max(1, streamCells.length);
      if (streamCells.length) streamIn = o.inflowStream;
    }
    const outLevel = v.riverSurf[H - 1]; // 南の端の外の水面（ここへ流れ出る）

    const vxAcc = new Float32Array(N), vzAcc = new Float32Array(N), dAcc = new Float32Array(N);
    let outAcc = 0, accSteps = 0;
    const active = new Uint8Array(N);

    let step = 0;
    function runOne() {
      // 水のある枡と、その隣だけを計算する
      active.fill(0);
      for (let i = 0; i < N; i++) {
        if (d[i] <= 0 && src[i] <= 0) continue;
        active[i] = 1;
        const x = i % W;
        if (x > 0) active[i - 1] = 1; if (x < W - 1) active[i + 1] = 1;
        if (i >= W) active[i - W] = 1; if (i < N - W) active[i + W] = 1;
      }
      let outStep = 0;
      for (let i = 0; i < N; i++) {
        if (!active[i]) { fL[i] = fR[i] = fU[i] = fD[i] = 0; continue; }
        const x = i % W, z = (i / W) | 0;
        const di = d[i];
        if (di <= 0) { fL[i] = fR[i] = fU[i] = fD[i] = 0; continue; }
        const hc = height[i] + di;
        // 底の摩擦は速さの 2 乗で効く（g n² |v| / d^(4/3)）。速さは今の管の流れから見積もる
        const dEff = Math.max(di, 0.03);
        const vmag = (fL[i] + fR[i] + fU[i] + fD[i]) * 0.5 / dEff;
        const damp = 1 / (1 + dt * g * o.roughness * o.roughness * vmag / Math.pow(dEff, 4 / 3));
        let l = x > 0 ? Math.max(0, fL[i] * damp + dt * g * (hc - height[i - 1] - d[i - 1])) : 0;
        let r = x < W - 1 ? Math.max(0, fR[i] * damp + dt * g * (hc - height[i + 1] - d[i + 1])) : 0;
        let u = z > 0 ? Math.max(0, fU[i] * damp + dt * g * (hc - height[i - W] - d[i - W])) : 0;
        let dn = z < H - 1 ? Math.max(0, fD[i] * damp + dt * g * (hc - height[i + W] - d[i + W])) : Math.max(0, fD[i] * damp + dt * g * (hc - outLevel));
        const sum = (l + r + u + dn) * dt;
        if (sum > di) { const k = di / sum; l *= k; r *= k; u *= k; dn *= k; }
        fL[i] = l; fR[i] = r; fU[i] = u; fD[i] = dn;
        if (z === H - 1) outStep += dn;
      }
      for (let i = 0; i < N; i++) {
        if (!active[i]) continue;
        const x = i % W, z = (i / W) | 0;
        const inflow = (x > 0 ? fR[i - 1] : 0) + (x < W - 1 ? fL[i + 1] : 0) + (z > 0 ? fD[i - W] : 0) + (z < H - 1 ? fU[i + W] : 0);
        const outflow = fL[i] + fR[i] + fU[i] + fD[i];
        d[i] = Math.max(0, d[i] + dt * (inflow - outflow + src[i]));
      }
      if (step >= o.steps - o.averageSteps) {
        accSteps++; outAcc += outStep;
        for (let i = 0; i < N; i++) {
          if (d[i] <= 0) continue;
          const x = i % W, z = (i / W) | 0;
          // 枡を通る流れ（m³/s。幅 1 m あたり）を深さで割って速さにする
          const qx = 0.5 * ((x > 0 ? fR[i - 1] : 0) - fL[i] + fR[i] - (x < W - 1 ? fL[i + 1] : 0));
          const qz = 0.5 * ((z > 0 ? fD[i - W] : 0) - fU[i] + fD[i] - (z < H - 1 ? fU[i + W] : 0));
          vxAcc[i] += qx; vzAcc[i] += qz; dAcc[i] += d[i];
        }
      }
      step++;
    }

    function finish() {
    const depth = new Float32Array(N), vx = new Float32Array(N), vz = new Float32Array(N), speed = new Float32Array(N), foam = new Float32Array(N);
    for (let i = 0; i < N; i++) {
      const dm = dAcc[i] / accSteps;
      depth[i] = dm;
      if (dm < o.wetDepth) continue;
      vx[i] = (vxAcc[i] / accSteps) / Math.max(dm, 0.05);
      vz[i] = (vzAcc[i] / accSteps) / Math.max(dm, 0.05);
      speed[i] = Math.hypot(vx[i], vz[i]);
    }
    // 泡: 速くて浅い所（瀬）、滝つぼ、沢の落ち込み。少しぼかす
    const impacts = fallsImpacts(v.layout);
    const raw = new Float32Array(N);
    for (let i = 0; i < N; i++) {
      if (depth[i] < o.wetDepth) continue;
      const x = i % W, z = (i / W) | 0;
      // 速さ 1.6 m/s から泡が出始め、2.6 m/s で最も多い。深い所ほど泡は消える（数は推測。V3 で見て直す）
      let f = smoothstep(1.6, 2.6, speed[i]) * smoothstep(0.6, 0.1, depth[i]);
      // 滝の落ちる所の泡（二股の滝は半径 7 m、段々の落ち込みは 3 m で薄れる）
      for (const p of impacts) f = Math.max(f, smoothstep(p.r, p.r * 0.25, Math.hypot(x - p.x, (z - p.z) * 1.2)));
      if (kind[i] === KIND.FALLS) f = 1;
      raw[i] = clamp(f, 0, 1);
    }
    for (let z = 0; z < H; z++) for (let x = 0; x < W; x++) {
      const i = z * W + x;
      if (depth[i] < o.wetDepth) continue;
      let s = 0, n = 0;
      for (let a = -1; a <= 1; a++) for (let b = -1; b <= 1; b++) {
        const xx = x + b, zz = z + a; if (xx < 0 || zz < 0 || xx >= W || zz >= H) continue;
        s += raw[zz * W + xx]; n++;
      }
      foam[i] = s / n;
    }
    const flow = { depth, vx, vz, speed, foam, inflow: o.inflowMain + streamIn, outflow: outAcc / accSteps, params: o };
    v.flow = flow;
    return flow;
    }

    return {
      total: o.steps,
      get done() { return step >= o.steps; },
      get progress() { return step / o.steps; },
      step(n) { for (let k = 0; k < n && step < o.steps; k++) runOne(); return step >= o.steps; },
      finish,
    };
  }

  function bakeFlow(v, opts) {
    const b = createFlowBaker(v, opts);
    b.step(b.total);
    return b.finish();
  }

  // 流れを数で見る（試しと画面の表に使う）
  function measureFlow(v) {
    const { W, H, kind } = v;
    const f = v.flow, wd = f.params.wetDepth;
    let leak = 0, wet = 0, down = 0, channel = 0, maxSpeed = 0, cascadeMaxSpeed = 0;
    const impactsM = fallsImpacts(v.layout);
    const SS = v.layout.stepStream;
    const fallsJetRow = new Uint8Array(H); // 段の落ちる面から下の 4 行（落ちる水の勢いの所）
    const lipRows = [], poolRows = [];
    if (SS) for (const [z0, drop] of SS.steps) {
      const n = drop >= 3 ? 3 : 1;
      for (let z = z0; z <= z0 + n + 4 && z < H; z++) fallsJetRow[z] = 1;
      for (let z = z0 - 3; z <= z0 - 1; z++) lipRows.push(z);
      for (let z = z0 + n + 3; z <= z0 + n + 6; z++) poolRows.push(z);
    }
    const meanRows = (rows) => {
      let s = 0, n = 0;
      for (const z of rows) for (let x = 0; x < W; x++) { const i = z * W + x; if (z >= 0 && z < H && f.depth[i] >= wd && kind[i] === KIND.WATER) { s += f.speed[i]; n++; } }
      return n ? s / n : 0;
    };
    const meanIn = (z0, z1) => {
      let s = 0, n = 0;
      for (let z = z0; z <= z1; z++) for (let x = 0; x < W; x++) { const i = z * W + x; if (f.depth[i] >= wd && kind[i] === KIND.WATER) { s += f.speed[i]; n++; } }
      return n ? s / n : 0;
    };
    for (let z = 0; z < H; z++) for (let x = 0; x < W; x++) {
      const i = z * W + x;
      if (f.depth[i] < wd) continue;
      wet++;
      // 滝の面・その口（落ちる直前の 1 行）・落ちる所は、落ちる水なので除く
      let nearFalls = false;
      for (let a = -1; a <= 1 && !nearFalls; a++) for (let b = -1; b <= 1 && !nearFalls; b++) {
        const xx = x + b, zz = z + a; if (xx >= 0 && zz >= 0 && xx < W && zz < H && kind[zz * W + xx] === KIND.FALLS) nearFalls = true;
      }
      if (z < v.layout.plunge.lipZ) { if (!nearFalls && f.speed[i] > cascadeMaxSpeed) cascadeMaxSpeed = f.speed[i]; } // 段々の流れ（白い急流として作った所）は別に数える
      else if (!nearFalls && !fallsJetRow[z] && !impactsM.some(p => Math.hypot(x - p.x, z - p.z) < p.r * 0.6) && f.speed[i] > maxSpeed) maxSpeed = f.speed[i];
      // 川・沢・滝（とその 1 m の縁）の外に水が出たら漏れ
      let near = false;
      for (let a = -1; a <= 1 && !near; a++) for (let b = -1; b <= 1 && !near; b++) {
        const xx = x + b, zz = z + a; if (xx < 0 || zz < 0 || xx >= W || zz >= H) continue;
        const k = kind[zz * W + xx]; if (k === KIND.WATER || k === KIND.STREAM || k === KIND.FALLS) near = true;
      }
      if (!near) leak++;
      if (kind[i] === KIND.WATER && f.speed[i] > 0.05) { channel++; if (f.vz[i] > 0) down++; }
    }
    // 滝つぼの池の静かな所（滝の落ちる所から 12 m より遠い池の中）の平均の速さ
    const PL = v.layout.plunge;
    let ps = 0, pn = 0;
    for (let z = 0; z < H; z++) for (let x = 0; x < W; x++) {
      const i = z * W + x;
      if (f.depth[i] < wd || plungeQ(PL, x, z).q >= 1) continue;
      if (PL.chutes.some(c => Math.hypot(x - c.x, z - (PL.lipZ + 3.5)) < 11)) continue;
      ps += f.speed[i]; pn++;
    }
    // 二股の両方に水が流れているか（口の 1 行上の、滝の幅の平均の水深）
    const chuteDepth = PL.chutes.map(c => {
      let s = 0, n = 0;
      for (let x = Math.round(c.x - c.half); x <= Math.round(c.x + c.half); x++) { s += f.depth[(PL.lipZ - 1) * W + x]; n++; }
      return s / n;
    });
    return {
      plungeCalmSpeed: pn ? ps / pn : 0, chuteDepth, cascadeMaxSpeed,
      wetCells: wet, leakCells: leak, downstreamShare: channel ? down / channel : 0,
      riffleSpeed: SS ? meanRows(lipRows) : meanIn(100, 135), poolSpeed: SS ? meanRows(poolRows) : meanIn(180, 200), glideSpeed: meanIn(225, 280), maxSpeed,
      inflow: f.inflow, outflow: f.outflow,
    };
  }

  // 書き出し（仮の形。proto_valley_plan.md の「書き出しの形」）
  function exportFiles(v) {
    const meta = {
      version: v.version, width: v.W, height: v.H, cellSize: v.cell,
      origin: "北西の角。x は東、z は南。行は北から南",
      files: {
        height: { name: "valley_height.r32", format: "float32 little-endian, m" },
        water: { name: "valley_water.r32", format: "float32 little-endian, m。水の無い所は " + NO_WATER },
        walk: { name: "valley_walk.r8", format: "uint8, 0 か 255" },
      },
    };
    const walk8 = new Uint8Array(v.W * v.H);
    for (let i = 0; i < walk8.length; i++) walk8[i] = v.walk[i] ? 255 : 0;
    const out = {
      "valley_height.r32": new Uint8Array(v.height.buffer.slice(0)),
      "valley_water.r32": new Uint8Array(v.water.buffer.slice(0)),
      "valley_walk.r8": walk8,
    };
    if (v.flow) {
      // 流れ（V2）: 向きと速さ（x, z の 2 つを並べた float32）、焼いた水深、泡の多さ
      const n = v.W * v.H, rg = new Float32Array(n * 2), foam8 = new Uint8Array(n);
      for (let i = 0; i < n; i++) { rg[i * 2] = v.flow.vx[i]; rg[i * 2 + 1] = v.flow.vz[i]; foam8[i] = Math.round(clamp(v.flow.foam[i], 0, 1) * 255); }
      out["valley_flow.rg32"] = new Uint8Array(rg.buffer);
      out["valley_flowdepth.r32"] = new Uint8Array(v.flow.depth.buffer.slice(0));
      out["valley_foam.r8"] = foam8;
      meta.files.flow = { name: "valley_flow.rg32", format: "float32 × 2（x の速さ、z の速さ。m/s）little-endian" };
      meta.files.flowDepth = { name: "valley_flowdepth.r32", format: "float32 little-endian, m（焼いた水深）" };
      meta.files.foam = { name: "valley_foam.r8", format: "uint8, 0〜255（泡の多さ）" };
      meta.flowParams = v.flow.params;
    }
    out["valley_meta.json"] = JSON.stringify(meta, null, 2);
    // 岩の場所（景色の段 s2a。ゲームが岩の Mesh を置く。meta には載せない（前の書き出しと同じバイトのままにする））
    if (v.boulders) {
      const P = v.layout.plunge, R = v.layout.lookoutRock;
      out["valley_rocks.json"] = JSON.stringify({
        version: v.version,
        origin: "北西の角。x は東、z は南（試作の座標）。angle は x から z への回り（ラジアン）。大岩は長い向きの半径 radius、短い向きは radius ÷ stretch。base は真ん中の地面の高さ、top は base からの高さ",
        boulders: v.boulders.map(b => ({ x: b.x, z: b.z, radius: +b.radius.toFixed(4), top: +b.top.toFixed(4), angle: +b.angle.toFixed(5), stretch: b.stretch, base: +b.base.toFixed(4) })),
        fallsRock: P && P.rock ? Object.assign({}, P.rock) : null,
        lookoutRock: R ? { x: R.x, z: R.z, radius: R.radius, top: R.top, rampLength: R.rampLength } : null,
        channelRocks: (v.channelRocks || []).map(c => ({ x: c.x, z: c.z, radius: +c.radius.toFixed(4), top: +c.top.toFixed(4), surface: +c.surface.toFixed(4) })),
      }, null, 2);
    }
    return out;
  }

  const API = { VERSION, DEFAULT_LAYOUT, KIND, NO_WATER, FLOW_DEFAULTS, buildValley, computeSlope, computeWalkable, walkDistances, measure, createFlowBaker, bakeFlow, measureFlow, fallsImpacts, plungeQ, exportFiles, sampleLineX, fbm };
  if (typeof module !== "undefined" && module.exports) module.exports = API;
  else root.ValleyCore = API;
})(typeof globalThis !== "undefined" ? globalThis : this);
