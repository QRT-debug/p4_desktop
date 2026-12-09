/**
 * 酷狗加密音频（.kgm / .kgma / .kgg）→ flac / mp3 —— 一条命令搞定 v3 和 v5
 *
 * 用法：
 *   node tools/kugou_decrypt.js "D:\KuGou\KugouMusic"               # 解目录下所有加密文件
 *   node tools/kugou_decrypt.js a.kgma b.kgg -o D:\out
 *
 * 原理（每一步都是实测出来的，别凭记忆改）：
 *   v3（kgma/kgm）：header 里能自己解析出掩码 ⇒ 直接解。
 *   v5（kgg，蝰蛇音质）：还需要 **ekey**，它不在文件里，而在酷狗客户端数据库
 *     %APPDATA%\KuGou8\KGMusicV3.db 的 `DownloadItem.EnKey`，**该数据库本身也加密**，
 *     要用 KuGou.decryptDatabase 解开才是标准 SQLite。
 *   ★ 解密时**必须把音频段单独抠出来**、offset 传 0；整块 buffer 拿去解（哪怕 offset
 *     传 header.offsetToData）出来是乱码。
 *   ★ fromHeaderV5 的 ekey 参数要传**字符串**（传 Buffer 会报 charCodeAt）。
 */
const fs = require("fs");
const os = require("os");
const path = require("path");
const { execFileSync } = require("child_process");
let lib;
try {
  lib = require(path.join(__dirname, "kugou", "node_modules", "@clamber_l", "crypto"));
} catch (e) {
  lib = require("@clamber_l/crypto");
}

const EXTS = [".kgm", ".kgma", ".kgg", ".kgmz"];

function findDb() {
  const cands = [
    path.join(process.env.APPDATA || "", "KuGou8", "KGMusicV3.db"),
    path.join(process.env.APPDATA || "", "KuGou", "KGMusicV3.db"),
    path.join(process.env.LOCALAPPDATA || "", "KuGou8", "KGMusicV3.db"),
  ];
  return cands.find((p) => fs.existsSync(p)) || null;
}

/** 解密客户端数据库并取出 { 歌名: ekey }（用 python 查 sqlite，Node 没有内置） */
function loadEkeys() {
  const db = findDb();
  if (!db) {
    console.log("  (没找到酷狗客户端数据库，v5 的歌会解不了)");
    return {};
  }
  const tmp = path.join(os.tmpdir(), "kgm_plain.db");
  const buf = Buffer.from(fs.readFileSync(db));
  lib.KuGou.decryptDatabase(buf);
  if (buf.subarray(0, 6).toString("latin1") !== "SQLite") {
    console.log("  (数据库解密失败)");
    return {};
  }
  fs.writeFileSync(tmp, buf);
  const py = [
    "import sqlite3, json, sys",
    "c = sqlite3.connect(sys.argv[1])",
    "out = {}",
    "for n, k in c.execute('select FileName, EnKey from DownloadItem'):",
    "    if n and k: out[n] = k",
    "print(json.dumps(out, ensure_ascii=False))",
  ].join("\n");
  try {
    const txt = execFileSync("python", ["-c", py, tmp], { encoding: "utf8", maxBuffer: 1 << 26 });
    const m = JSON.parse(txt);
    console.log("  从客户端数据库取到 " + Object.keys(m).length + " 条 ekey");
    return m;
  } catch (e) {
    console.log("  (查 ekey 失败：" + e.message.split("\n")[0] + ")");
    return {};
  }
}

function pickEkey(ekeys, base) {
  if (ekeys[base]) return ekeys[base];
  const hit = Object.keys(ekeys).find((k) => k.includes(base) || base.includes(k));
  return hit ? ekeys[hit] : null;
}

function decodeOne(src, outdir, ekeys) {
  const buf = fs.readFileSync(src);
  if (buf.length < 0x400) return "文件太小";
  const head = buf.subarray(0, 0x400);
  const hdr = new lib.KuGouHeader(head);
  const base = path.basename(src, path.extname(src));

  let kg;
  if (hdr.version >= 5) {
    const ek = pickEkey(ekeys, base);
    if (!ek) return "v5 需要 ekey，但数据库里没有这首歌的记录";
    kg = lib.KuGou.fromHeaderV5(hdr, ek);
  } else {
    kg = lib.KuGou.from_header(head);
  }

  const audio = Buffer.from(buf.subarray(hdr.offsetToData));
  kg.decrypt(audio, 0);

  const magic = audio.subarray(0, 4).toString("latin1");
  let ext = null;
  if (magic === "fLaC") ext = ".flac";
  else if (magic.startsWith("ID3") || (audio[0] === 0xff && (audio[1] & 0xe0) === 0xe0)) ext = ".mp3";
  if (!ext) return "解出非法文件头 " + audio.subarray(0, 4).toString("hex");

  const out = path.join(outdir, base + ext);
  fs.writeFileSync(out, audio);
  return "v" + hdr.version + " → " + path.basename(out) + " (" + (audio.length / 1048576).toFixed(1) + " MB)";
}

(async () => {
  await (lib.ready || Promise.resolve());

  const args = process.argv.slice(2);
  let outdir = null;
  const inputs = [];
  for (let i = 0; i < args.length; i++) {
    if (args[i] === "-o") outdir = args[++i];
    else inputs.push(args[i]);
  }
  if (!inputs.length) {
    console.log("用法: node tools/kugou_decrypt.js <目录或文件...> [-o 输出目录]");
    process.exit(1);
  }

  const files = [];
  for (const p of inputs) {
    if (fs.statSync(p).isDirectory()) {
      for (const f of fs.readdirSync(p)) {
        if (EXTS.includes(path.extname(f).toLowerCase())) files.push(path.join(p, f));
      }
    } else {
      files.push(p);
    }
  }

  const needV5 = files.some((f) => f.toLowerCase().endsWith(".kgg"));
  const ekeys = needV5 ? loadEkeys() : {};

  let ok = 0;
  for (const f of files) {
    const target = outdir || path.dirname(f);
    fs.mkdirSync(target, { recursive: true });
    try {
      const r = decodeOne(f, target, ekeys);
      if (r.startsWith("v")) ok++;
      console.log((r.startsWith("v") ? "✓ " : "✗ ") + path.basename(f) + "  " + r);
    } catch (e) {
      console.log("✗ " + path.basename(f) + "  " + e.message);
    }
  }
  console.log("\n成功 " + ok + "/" + files.length +
              "。产出的 flac/mp3 可直接喂 tools/mp3_to_wav.py 或图形工具（48k/16bit/单声道）。");
})();
