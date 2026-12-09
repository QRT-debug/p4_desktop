/**
 * 酷狗加密音频（.kgm / .kgma / .kgg）→ flac / mp3
 *
 * 依赖 @clamber_l/crypto（Project Unlock Music 的 WASM 加解密库，本地跑，文件不上传）。
 * 关键点（我自己踩出来的）：**必须把音频段单独拷出来解**，且 offset 传 0；
 * 直接把整块 buffer 拿去解密（哪怕 offset 传 header.offsetToData）出来是乱码。
 *
 * 用法：
 *   node tools/kugou_decrypt.js "D:\KuGou\KugouMusic"          # 处理目录下所有加密文件
 *   node tools/kugou_decrypt.js a.kgma b.kgg -o D:\out
 */
const fs = require("fs");
const path = require("path");
let lib;
try {
  lib = require(path.join(__dirname, "kugou", "node_modules", "@clamber_l", "crypto"));
} catch (e) {
  lib = require("@clamber_l/crypto");
}

const EXTS = [".kgm", ".kgma", ".kgg", ".kgmz"];

function decodeOne(src, outdir) {
  const buf = fs.readFileSync(src);
  if (buf.length < 0x400) {
    return "too small";
  }
  const head = buf.subarray(0, 0x400);
  const hdr = new lib.KuGouHeader(head);
  const kg = lib.KuGou.from_header(head);

  const audio = Buffer.from(buf.subarray(hdr.offsetToData));
  kg.decrypt(audio, 0);

  const magic = audio.subarray(0, 4).toString("latin1");
  let ext;
  if (magic === "fLaC") {
    ext = ".flac";
  } else if (magic.startsWith("ID3") || (audio[0] === 0xff && (audio[1] & 0xe0) === 0xe0)) {
    ext = ".mp3";
  } else {
    return "unknown payload (" + audio.subarray(0, 4).toString("hex") + ")";
  }

  const out = path.join(outdir, path.basename(src, path.extname(src)) + ext);
  fs.writeFileSync(out, audio);
  return "v" + hdr.version + " → " + path.basename(out) + " (" + (audio.length / 1048576).toFixed(1) + " MB)";
}

(async () => {
  await (lib.ready || Promise.resolve());

  const args = process.argv.slice(2);
  let outdir = null;
  const inputs = [];
  for (let i = 0; i < args.length; i++) {
    if (args[i] === "-o") {
      outdir = args[++i];
    } else {
      inputs.push(args[i]);
    }
  }
  if (!inputs.length) {
    console.log('用法: node tools/kugou_decrypt.js <目录或文件...> [-o 输出目录]');
    process.exit(1);
  }

  const files = [];
  for (const p of inputs) {
    const st = fs.statSync(p);
    if (st.isDirectory()) {
      for (const f of fs.readdirSync(p)) {
        if (EXTS.includes(path.extname(f).toLowerCase())) {
          files.push(path.join(p, f));
        }
      }
    } else {
      files.push(p);
    }
  }

  for (const f of files) {
    const target = outdir || path.dirname(f);
    fs.mkdirSync(target, { recursive: true });
    try {
      console.log("✓ " + path.basename(f) + "  " + decodeOne(f, target));
    } catch (e) {
      console.log("✗ " + path.basename(f) + "  " + e.message);
    }
  }
  console.log("\n完成 " + files.length + " 个。产出的 flac/mp3 可直接喂 tools/mp3_to_wav.py 或图形工具。");
})();
