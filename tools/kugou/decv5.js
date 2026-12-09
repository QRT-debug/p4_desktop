const fs = require('fs');
const path = require('path');
const lib = require(path.join(__dirname, 'node_modules', '@clamber_l', 'crypto'));

(async () => {
  await (lib.ready || Promise.resolve());
  const map = JSON.parse(fs.readFileSync('C:/Users/Admin/AppData/Local/Temp/ekey.json', 'utf8'));
  const dir = 'D:/KuGou/KugouMusic';
  const outdir = path.join(dir, 'decoded');
  fs.mkdirSync(outdir, { recursive: true });

  for (const f of fs.readdirSync(dir)) {
    if (!f.toLowerCase().endsWith('.kgg')) continue;
    const base = path.basename(f, '.kgg');
    const rec = map[base] || Object.entries(map).find(([k]) => base.includes(k) || k.includes(base))?.[1];
    if (!rec || !rec.ekey) { console.log('✗ ' + f + '  没有 EnKey'); continue; }

    const buf = fs.readFileSync(path.join(dir, f));
    const head = buf.subarray(0, 0x400);
    const hdr = new lib.KuGouHeader(head);
    // ★ v5：ekey 是 base64，先解码成字节再交给解密器
    // ekey 传**字符串**（库内部自己 base64 解码），传 Buffer 会报 charCodeAt
    const kg = lib.KuGou.fromHeaderV5(hdr, rec.ekey);
    const audio = Buffer.from(buf.subarray(hdr.offsetToData));
    kg.decrypt(audio, 0);
    const magic = audio.subarray(0, 4).toString('latin1');
    let ext = magic === 'fLaC' ? '.flac' : (magic.startsWith('ID3') ? '.mp3' : null);
    if (!ext) { console.log('✗ ' + f + '  解出非法头 ' + audio.subarray(0,4).toString('hex')); continue; }
    const out = path.join(outdir, base + ext);
    fs.writeFileSync(out, audio);
    console.log('✓ ' + f + '  v' + hdr.version + ' → ' + path.basename(out) + ' (' + (audio.length/1048576).toFixed(1) + ' MB)');
  }
})();
