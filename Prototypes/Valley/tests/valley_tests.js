// 谷の試作の決まりの試し（node で回す）。
// 使い方（Prototypes/Valley のフォルダで）: node tests/valley_tests.js
// node は Visual Studio に付いてくる物でよい（例: "C:/Program Files/Microsoft Visual Studio/18/Community/MSBuild/Microsoft/VisualStudio/NodeJs/node.exe"）。
"use strict";
const path = require("path");
const V = require(path.join(__dirname, "..", "valley_core.js"));

const results = [];
function check(name, ok, detail) { results.push({ name, ok: !!ok, detail }); }

const t0 = Date.now();
const v = V.buildValley();
const m = V.measure(v);
const ms = Date.now() - t0;

// 周りが閉じている（歩ける範囲が地図の端に届かない）
check("周りが閉じている", m.leakCells === 0, `端の枡 ${m.leakCells}`);
// 広さ: 北の端から南の端まで歩いて 4〜6 分（concept.md の目安）
check("端から端まで 4〜6 分", m.endToEndMin >= 4 && m.endToEndMin <= 6, `${m.endToEndMin.toFixed(2)} 分`);
// 川沿いの長さ 300〜400 m 前後、川と直角に 120〜200 m 前後（目安。少し外れてもよいので幅を持たせる）
check("南北の広がり 250〜330 m", m.spanZ >= 250 && m.spanZ <= 330, `${m.spanZ} m`);
check("東西の広がり 110〜178 m", m.spanX >= 110 && m.spanX <= 178, `${m.spanX} m`);
// 拠点が平ら
check("拠点が平ら（3° 以下）", m.campMaxSlopeDeg <= 3, `${m.campMaxSlopeDeg.toFixed(2)}°`);
// 浅瀬で西岸へ渡れる
check("西岸へ渡れる", m.westReachCells > 500, `西岸の歩ける枡 ${m.westReachCells}`);
// 滝つぼと峡谷の淵は深い（歩いて入れない）
check("滝つぼが深い（3 m 以上）", m.plungeDepth >= 3, `${m.plungeDepth.toFixed(2)} m`);
check("二股の滝が見上げる大きさ（落差 15 m 以上）", m.fallsDrop >= 15, `${m.fallsDrop.toFixed(1)} m`);
check("段々の流れの上から滝つぼまで 20 m 以上", m.totalDrop >= 20, `${m.totalDrop.toFixed(1)} m`);
check("雨やどりの岩屋へ歩いて行ける", m.shelterReach, m.shelterReach ? "行ける" : "行けない");
check("岩屋の床が平ら（5° 以下）", m.shelterSlopeDeg <= 5, `${m.shelterSlopeDeg.toFixed(1)}°`);
{
  // 「印の一覧」の「ここに立つ」の位置は、どれも歩ける所
  const bad = [];
  for (const mk of v.layout.markers) {
    if (!mk.view) continue;
    const x = Math.round(mk.view.shelter ? v.shelter.x0 + 1.5 : mk.view.x), z = Math.round(mk.view.shelter ? v.shelter.z : mk.view.z);
    if (!v.walk[z * v.W + x]) bad.push(mk.id);
  }
  check("印の「ここに立つ」の位置が歩ける所", bad.length === 0, bad.length ? `歩けない印 ${bad.join(",")}` : "全部歩ける");
}
{
  // 見せ場の絵（基準の絵）: 8 枚以上、位置はどれも歩ける所、時刻は決まった中から
  const times = ["morning", "day", "cloudy", "evening", "night"];
  const bad = [];
  for (const sh of v.layout.shots) {
    const x = Math.round(sh.view.shelter ? v.shelter.x0 + 1.5 : sh.view.x), z = Math.round(sh.view.shelter ? v.shelter.z : sh.view.z);
    if (!v.walk[z * v.W + x] || !times.includes(sh.time)) bad.push(sh.id);
  }
  check("見せ場の絵が 8 枚以上で、位置が歩ける所", v.layout.shots.length >= 8 && bad.length === 0, bad.length ? `だめな絵 ${bad.join(",")}` : `${v.layout.shots.length} 枚`);
}
check("見晴らしの丘が川より 15 m 以上高い", m.overlookRise >= 15, `${m.overlookRise.toFixed(1)} m`);
check("見晴らしの丘の上へ歩いて行ける", m.overlookReach, m.overlookReach ? "行ける" : "行けない");
check("見晴らしの丘から川が見える（2 m ごとに数えて 150 枡以上）", m.overlookSeesWater >= 150, `${m.overlookSeesWater} 枡`);
{
  const pc = m.propCount;
  check("境目の物: 東に巨木・倒木・笹藪がある", (pc.tree || 0) >= 6 && (pc.log || 0) >= 6 && (pc.sasa || 0) >= 6, JSON.stringify(pc));
  check("境目の物: 西に巨岩の重なりとシダの藪がある", (pc.rockPile || 0) >= 4 && (pc.fern || 0) >= 6, JSON.stringify(pc));
  check("境目の物: 藪で歩きが遅くなる所がある（歩ける枡のうち）", m.slowCells > 100, `${m.slowCells} 枡`);
  let onWalk = 0;
  for (let i = 0; i < v.W * v.H; i++) if (v.blocked[i] && v.walk[i]) onWalk++;
  check("境目の物: ふさいだ所は歩ける範囲に入らない", onWalk === 0, `${onWalk} 枡`);
}
check("段々の落ち込みが 2 段以上", m.stepCount >= 2, `${m.stepCount} 段`);
check("二股の間に苔の大岩がある（30 枡以上）", m.mossRock >= 30, `${m.mossRock} 枡`);
check("滝つぼが池のように広い（800 m² 以上）", m.poolArea >= 800, `${m.poolArea} m²`);
{
  // 入り江は元の楕円より長く（1.05 倍より上）、岬は短く（0.95 倍より下）
  const bad = m.poolFeatures.filter(f => f.sign > 0 ? f.ratio <= 1.05 : f.ratio >= 0.95);
  check("滝つぼの池の縁が楕円から出入りしている（入り江と岬）", m.poolFeatures.length >= 3 && bad.length === 0, m.poolFeatures.map(f => `${f.name} ${f.ratio.toFixed(2)}`).join("、"));
}
check("入り江に苔の小さな岩の島がある", m.isletCells >= 4, `${m.isletCells} 枡`);
check("滝つぼの浜を歩ける（150 枡以上）", m.beachWalk >= 150, `${m.beachWalk} 枡`);
check("峡谷の淵が深い（2 m 以上）", m.canyonDepth >= 2, `${m.canyonDepth.toFixed(2)} m`);
// 歩ける範囲に、深い水と崖が入っていない
{
  let bad = 0;
  for (let i = 0; i < v.W * v.H; i++) {
    if (!v.walk[i]) continue;
    const depth = v.water[i] === V.NO_WATER ? 0 : v.water[i] - v.height[i];
    if (depth > v.layout.walk.maxWaterDepth + 1e-4 || v.kind[i] === V.KIND.CLIFF || v.kind[i] === V.KIND.FALLS) bad++;
  }
  check("歩ける範囲に深い水と崖が無い", bad === 0, `${bad} 枡`);
}
// 見せ場の印 1〜9 のうち、立てる所（滝と峡谷の淵は水の上なので、近くの岸）に歩いて行ける
{
  const dist = V.walkDistances(v);
  const far = [];
  for (const mk of v.layout.markers) {
    let best = Infinity;
    for (let dz = -12; dz <= 12; dz++) for (let dx = -12; dx <= 12; dx++) {
      const x = mk.x + dx, z = mk.z + dz;
      if (x < 0 || z < 0 || x >= v.W || z >= v.H) continue;
      best = Math.min(best, dist[z * v.W + x]);
    }
    if (!Number.isFinite(best)) far.push(mk.id);
  }
  check("見せ場の印の近くへ歩いて行ける", far.length === 0, far.length ? `行けない印 ${far.join(",")}` : "全部行ける");
}
// 段になって落ちる渓流（2026-11-24。layout.stepStream があるときだけ。手元の計画のフォルダの plan_fishing/final_gorge_stream.md の g1）
if (v.layout.stepStream) {
  const S = v.layout.stepStream;
  const drops = S.steps.map(st => st[1]);
  check("渓流: 段が 15〜25 か所", drops.length >= 15 && drops.length <= 25, `${drops.length} か所`);
  check("渓流: 3〜6 m の小さな滝が 2〜3 つ", drops.filter(d => d >= 3 && d <= 6).length >= 2 && drops.filter(d => d >= 3).length <= 3, `${drops.filter(d => d >= 3).join("、")} m`);
  const totalDrop = S.surf - v.riverSurf[v.H - 1];
  check("渓流: 滝つぼの出口から下流の端まで 18〜25 m 下がる", totalDrop >= 18 && totalDrop <= 25, `${totalDrop.toFixed(1)} m`);
  let wMin = Infinity, wMax = 0;
  for (let z = S.from + 14; z < v.H; z++) { const w = v.riverHalf[z] * 2; wMin = Math.min(wMin, w); wMax = Math.max(wMax, w); }
  check("渓流: 滝つぼより下の川幅は 3〜10 m（峡谷の淵まで）", wMin >= 3 && wMax <= 10.5, `${wMin.toFixed(1)}〜${wMax.toFixed(1)} m`);
  let fallsRowCells = 0;
  for (let z = S.from; z < v.H; z++) for (let x = 0; x < v.W; x++) if (v.kind[z * v.W + x] === 8) fallsRowCells++;
  check("渓流: 段の落ちる面がある", fallsRowCells > 100, `${fallsRowCells} 枡`);
  check("渓流: 川の中の大岩が 50 個以上", v.channelRocks.length >= 50, `${v.channelRocks.length} 個`);
  const f = V.exportFiles(v);
  const rocks = JSON.parse(f["valley_rocks.json"]);
  check("渓流: 川の中の大岩を書き出す", rocks.channelRocks.length === v.channelRocks.length && rocks.boulders.length === v.boulders.length, `川の中 ${rocks.channelRocks.length}、森 ${rocks.boulders.length}`);
}
// 同じ配置からは同じ谷（決まった乱数）
{
  const v2 = V.buildValley();
  let diff = 0;
  for (let i = 0; i < v.W * v.H; i++) if (v.height[i] !== v2.height[i]) diff++;
  check("同じ配置から同じ谷", diff === 0, `違う枡 ${diff}`);
}
// 書き出しの大きさ
{
  const f = V.exportFiles(v);
  const n = v.W * v.H;
  const ok = f["valley_height.r32"].length === n * 4 && f["valley_water.r32"].length === n * 4 && f["valley_walk.r8"].length === n;
  check("書き出しの大きさ", ok, `高さ ${f["valley_height.r32"].length} バイト`);
}
check("作る時間（2 秒以内）", ms < 2000, `${ms} ms`);

// ---- V2: 川の流れ ----
{
  const t1 = Date.now();
  V.bakeFlow(v);
  const bakeMs = Date.now() - t1;
  const F = V.measureFlow(v);
  check("流れ: 川の外へ漏れない", F.leakCells === 0, `漏れた枡 ${F.leakCells}`);
  check("流れ: 落ち着いた（出る水が入る水の ±15%）", Math.abs(F.outflow - F.inflow) <= F.inflow * 0.15, `入る ${F.inflow.toFixed(2)}、出る ${F.outflow.toFixed(2)} m³/s`);
  check("流れ: 下流を向く（95% 以上）", F.downstreamShare >= 0.95, `${(F.downstreamShare * 100).toFixed(1)} %`);
  // 段の渓流（2026-11-24。layout.stepStream）は、瀬を段の落ち口の上、淵を段の下で測る。急な渓流の段の下の淵は、穏やかな川の淵ほど遅くないので 3 倍にする
  const isStepStream = !!v.layout.stepStream;
  const riffleRatio = isStepStream ? 3 : 5;
  check(`流れ: 瀬は淵より速い（${riffleRatio} 倍以上）`, F.riffleSpeed >= F.poolSpeed * riffleRatio, `瀬 ${F.riffleSpeed.toFixed(2)}、淵 ${F.poolSpeed.toFixed(2)} m/s`);
  check("流れ: 瀬は 1〜3 m/s", F.riffleSpeed >= 1 && F.riffleSpeed <= 3, `${F.riffleSpeed.toFixed(2)} m/s`);
  // 段の渓流は、落ち口の上の薄い水が速くなるので 7 m/s まで（段の落ちる面と、その下の 4 行は除く）
  const maxSpeedLimit = isStepStream ? 7 : 4;
  check(`流れ: 滝つぼより下の川でいちばん速い所は ${maxSpeedLimit} m/s まで（滝の面と口と落ちる所を除く）`, F.maxSpeed <= maxSpeedLimit, `${F.maxSpeed.toFixed(2)} m/s。段々の流れは ${F.cascadeMaxSpeed.toFixed(2)} m/s`);
  check("流れ: 滝つぼの静かな所は 0.15 m/s まで（池のよう）", F.plungeCalmSpeed <= 0.15, `${F.plungeCalmSpeed.toFixed(3)} m/s`);
  check("流れ: 二股の両方に水が流れる", F.chuteDepth.every(d => d > 0.01), `口の水深 ${F.chuteDepth.map(d => d.toFixed(3)).join("、")} m`);
  // 泡は川の一部だけ（瀬と滝つぼ）。濡れた枡のうち泡の多い所（0.5 以上）は 3〜35%
  let wet = 0, foamy = 0;
  for (let i = 0; i < v.W * v.H; i++) { if (v.flow.depth[i] < v.flow.params.wetDepth) continue; wet++; if (v.flow.foam[i] >= 0.5) foamy++; }
  check("流れ: 泡は川の一部だけ（3〜35%）", foamy / wet >= 0.03 && foamy / wet <= 0.35, `${(foamy / wet * 100).toFixed(1)} %`);
  check("流れ: 焼く時間（20 秒以内）", bakeMs < 20000, `${bakeMs} ms`);
  const f = V.exportFiles(v);
  check("流れ: 書き出しの大きさ", f["valley_flow.rg32"].length === v.W * v.H * 8 && f["valley_foam.r8"].length === v.W * v.H, `流れ ${f["valley_flow.rg32"].length} バイト`);
}

let failed = 0;
for (const r of results) { console.log(`${r.ok ? "OK  " : "失敗"} ${r.name}（${r.detail}）`); if (!r.ok) failed++; }
console.log(failed ? `\n${failed} 件失敗` : `\n全部 OK（${results.length} 件）`);
process.exit(failed ? 1 : 0);
