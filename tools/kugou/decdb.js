const fs = require('fs');
const path = require('path');
const lib = require(path.join(__dirname, 'node_modules', '@clamber_l', 'crypto'));
(async () => {
  await (lib.ready || Promise.resolve());
  const src = 'C:/Users/Admin/AppData/Roaming/KuGou8/KGMusicV3.db';
  const buf = Buffer.from(fs.readFileSync(src));
  console.log('db size', buf.length);
  lib.KuGou.decryptDatabase(buf.subarray(0));   // 原地解密
  const magic = buf.subarray(0, 16).toString('latin1');
  console.log('after decrypt magic:', JSON.stringify(magic));
  fs.writeFileSync('C:/Users/Admin/AppData/Local/Temp/kgm_plain.db', buf);
  console.log('saved plain db');
})();
