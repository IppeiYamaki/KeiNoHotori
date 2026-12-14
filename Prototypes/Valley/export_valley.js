// 谷の試作の形と焼いた流れを、ゲームの資産のフォルダへ書き出す（F2 の段 a）。
// 使い方（Prototypes/Valley のフォルダで）: node export_valley.js [出力のフォルダ]（既定は ../../Assets/Valley）
// 同じ入力なら同じ物が出る。谷の形か流れの決まりを直したら、回し直して資産をコミットする。
"use strict";
const fs = require("fs");
const path = require("path");
const V = require("./valley_core.js");

const outDir = path.resolve(process.argv[2] || path.join(__dirname, "..", "..", "Assets", "Valley"));
const valley = V.buildValley();
V.bakeFlow(valley);
fs.mkdirSync(outDir, { recursive: true });
let total = 0;
for (const [name, data] of Object.entries(V.exportFiles(valley))) {
  const bytes = typeof data === "string" ? Buffer.from(data + "\n", "utf8") : Buffer.from(data.buffer, data.byteOffset, data.byteLength);
  fs.writeFileSync(path.join(outDir, name), bytes);
  total += bytes.length;
  console.log(name + ": " + bytes.length + " バイト");
}
console.log("合わせて " + total + " バイト → " + outDir);
