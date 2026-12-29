// All stock copies read the immutable decoded E141 main.
function hexBytes(text) {
  requireMatch(typeof text === "string" && /^(?:[0-9a-f]{2}){1,256}$/.test(text));
  return Uint8Array.from(text.match(/../g), pair => parseInt(pair, 16));
}

async function makeProgram(main, plan) {
  requireMatch(plan.size === 3648512 && plan.size === fullRelease.entries[3].size &&
               plan.base.length === 3723 && plan.live.length === config.operations.live);
  const system = new Uint8Array(plan.size);
  system.set(main);
  for (const [ops, expected] of [[plan.base, plan.base_sha], [plan.live, fullRelease.entries[3].sha]]) {
    let end = 0;
    for (const op of ops) {
      const [at, src, n] = op;
      requireMatch(Number.isInteger(at) && at >= end);
      let change;
      if (op.length === 3) {
        requireMatch(Number.isInteger(src) && Number.isInteger(n) && src >= 0 && n > 0 && src + n <= main.length);
        change = main.subarray(src, src + n);
      } else {
        requireMatch(op.length === 2);
        change = hexBytes(src);
      }
      end = at + change.length;
      requireMatch(end <= system.length);
      system.set(change, at);
    }
    requireMatch(await sha(system) === expected, "系统补丁校验失败，已停止。");
  }
  return system;
}

// Match native_image.packed_prefix, including newest-first ties and overlapping runs.
function packedPrefix(data) {
  const out = [], heads = new Map(), previous = new Int32Array(data.length);
  const triple = i => (data[i] << 16) | (data[i + 1] << 8) | data[i + 2];
  let i = 0;
  while (i < data.length) {
    const flag = out.length;
    out.push(0);
    for (let bit = 0; bit < 8 && i < data.length; bit++) {
      let n = 1, distance = 0;
      if (i + 2 < data.length) {
        let start = heads.get(triple(i)) ?? -1;
        for (let count = 0; start >= 0 && i - start <= 4096 && count < 48; count++) {
          let len = 3;
          while (len < 18 && i + len < data.length && data[start + len] === data[i + len]) len++;
          if (len > n) { n = len; distance = i - start; }
          if (n === 18) break;
          start = previous[start];
        }
      }
      if (distance) {
        out[flag] |= 1 << bit;
        const pair = ((n - 3) << 12) | (distance - 1);
        out.push(pair & 255, pair >>> 8);
      } else out.push(data[i]);
      for (let pos = i; pos < i + n && pos + 2 < data.length; pos++) {
        const key = triple(pos);
        previous[pos] = heads.get(key) ?? -1;
        heads.set(key, pos);
      }
      i += n;
    }
  }
  return Uint8Array.from(out);
}

function packPages(seed) {
  const encoded = new Uint8Array(8627);
  const table = new DataView(encoded.buffer);
  let pos = 128;
  for (let page = 0; page < 64; page++) {
    const part = seed.subarray(page * 4096, (page + 1) * 4096);
    if (!part.some(x => x)) continue;
    table.setUint16(2 * page, pos, true);
    const packed = packedPrefix(part);
    encoded.set(packed, pos);
    pos += packed.length;
  }
  requireMatch(pos === encoded.length);
  return encoded;
}

function words(buf, at, ...values) {
  const view = new DataView(buf.buffer, buf.byteOffset, buf.length);
  values.forEach((x, i) => view.setUint32(at + 4 * i, x, true));
}

async function makeResource(main, system, plan, parts) {
  const seed = makeDefaults(main, plan);
  requireMatch(seed.length === 262144 &&
    await sha(seed) === "fd6ab7fb5ab9bd0a0c626861a0b5fd1c9e8d16d375318b48841575a8ce9df53d",
    "首次开机设置校验失败。");
  const region = 0x2079a000, base = 0x2078f000, temp = 0x20760000;
  // The seed immediately follows the linked service. The linker then aligns
  // code_end to four bytes before the compressed font begins.
  const pages = packPages(seed), prefix = 131072;
  const code = (parts.service.length + pages.length + 3) & ~3;
  requireMatch(parts.service.length > 0 && !(parts.service.length & 3) && code <= 28672);
  const tableOffset = 4 + parts.face.length;
  const font = new Uint8Array(tableOffset + 64 + parts.metrics.length), end = region + font.length;
  requireMatch(font.length + 144 === fullRelease.entries[2].size && end <= 0x207f0000);
  words(font, 0, parts.face.length);
  font.set(parts.face, 4);

  // Rebuild both scatter tables from the local program and the fixed memory layout.
  const table = font.subarray(tableOffset, tableOffset + 64), stockTable = system.subarray(0x30c, 0x33c);
  const fields = new DataView(stockTable.buffer, stockTable.byteOffset, stockTable.length);
  const [src, bss, length, zero] = [16, 20, 24, 28].map(i => fields.getUint32(i, true));
  const copy = fields.getUint32(12, true);
  requireMatch(bss === 0x20381f48 && bss + length === 0x20830e40);
  table.set(stockTable.subarray(0, 16));
  words(table, 16, src, bss, region - bss, zero, src, end, bss + length - end, zero);
  table.set(stockTable.subarray(32), 48);
  font.set(parts.metrics, tableOffset + table.length);

  const packed = packedPrefix(font.subarray(0, prefix));
  requireMatch(packed.length === 88696 && code + packed.length <= prefix);
  const res = new Uint8Array(font.length + 144);
  res.set(parts.service);
  res.set(pages, parts.service.length);
  res.set(packed, code);
  res.set(font.subarray(prefix), prefix);
  const records = res.subarray(font.length);
  words(records, 0, region, base, code, copy,
        region + code, temp, (packed.length + 3) & ~3, copy,
        temp, region, prefix, base + 0x8c);
  records.set(table.subarray(0, 16), 48);
  words(records, 64, 0, bss, base - bss, zero, 0, base + code, region - base - code, zero);
  records.set(table.subarray(48), 96);
  words(records, 112, src, 0x20830000, 0xe40, zero, src, end, 0x207f0000 - end, zero);
  return res;
}

async function makeManifest(system, res, han) {
  const man = new Uint8Array(256);
  man.set(new TextEncoder().encode("ICLIVE02"));
  words(man, 8, 705, 69, 141, 2, 1, 0x20005000, 0, 2);
  man.set(hexBytes(config.source), 40);
  man.set(hexBytes("c1cc96c130a70d566fa694a6a792817c2e177e783961fecc818167408691d300"), 72);
  let pos = 104;
  for (const data of [system, res, han]) {
    words(man, pos, data.length);
    man.set(hexBytes(await sha(data)), pos + 4);
    pos += 36;
  }
  words(man, pos, 0x2079a000, 0, 0);
  man.set(hexBytes(await sha(man.subarray(0, 224))), 224);
  return man;
}

const CRC_TABLE = Uint32Array.from({length: 256}, (_, n) => {
  let value = n;
  for (let i = 0; i < 8; i++) value = (value >>> 1) ^ (value & 1 ? 0xedb88320 : 0);
  return value >>> 0;
});
function crc32(data) {
  let crc = 0xFFFFFFFF;
  for (const byte of data) crc = CRC_TABLE[(crc ^ byte) & 255] ^ (crc >>> 8);
  return (crc ^ 0xFFFFFFFF) >>> 0;
}

// Reservation markers match tools/fresh_card705.py byte for byte (RSV1 / RSVP).
function catalogMarker() {
  const body = new Uint8Array(280), view = new DataView(body.buffer);
  view.setUint32(0, CAT_MAGIC, true);
  view.setUint32(4, TARGET, true);
  view.setUint32(16, 255, true);
  const out = new Uint8Array(CATALOG_BYTES);
  out.set(body);
  new DataView(out.buffer).setUint32(280, (crc32(body) ^ 0xFFFFFFFF) >>> 0, true);
  return out;
}
function pageMarker(page, side) {
  const out = new Uint8Array(PAGE_BYTES), view = new DataView(out.buffer);
  view.setUint32(0, PAGE_MAGIC, true);
  view.setUint32(4, TARGET, true);
  // base and stamp stay zero; page, side, version 1.
  view.setUint32(16, page, true);
  view.setUint32(20, side, true);
  view.setUint32(24, 1, true);
  view.setUint32(28, crc32(out.subarray(0, 28)), true);
  view.setUint32(4628, crc32(out.subarray(0, 4628)), true);
  return out;
}
function freshSet(runtime) {
  const entries = [], files = [];
  const add = (path, data) => { entries.push({path, size: data.length}); files.push(data); };
  for (const name of CATALOG_NAMES) add("IC-705/SYSTEM/" + name, catalogMarker());
  for (const name of PAGE_NAMES) {
    const page = parseInt(name.slice(4, 6), 16), side = name[6] === "B" ? 1 : 0;
    add("IC-705/SYSTEM/" + name, pageMarker(page, side));
  }
  for (const name of ["LIVE.MAN", "RES.BIN", "SYSTEM.BIN", "HAN.BIN"])
    add("IC-705/SYSTEM/" + name, runtime["IC-705/SYSTEM/" + name]);
  for (const name of ["APP.BIN", "BOOT.BIN"]) add("IC-705/" + name, runtime["IC-705/" + name]);
  return {entries, files};
}

// STORE records match the existing card archive, with fixed dates and no extra fields.
function makeZip(entries, files, size) {
  requireMatch(entries.length === files.length);
  const zip = new Uint8Array(size), view = new DataView(zip.buffer);
  let pos = 0;
  const u16 = n => { view.setUint16(pos, n, true); pos += 2; };
  const u32 = n => { view.setUint32(pos, n, true); pos += 4; };
  const add = data => { zip.set(data, pos); pos += data.length; };
  const records = files.map((data, i) => {
    requireMatch(data.length === entries[i].size);
    return {name:new TextEncoder().encode(entries[i].path), data, crc:crc32(data)};
  });
  function entry(file, central) {
    u32(central ? 0x02014b50 : 0x04034b50);
    if (central) u16(20);
    u16(20); u16(0); u16(0); u16(0); u16(33);
    u32(file.crc); u32(file.data.length); u32(file.data.length);
    u16(file.name.length); u16(0);
    if (central) { u16(0); u16(0); u16(0); u32(32); u32(file.offset); }
    add(file.name);
  }
  for (const file of records) { file.offset = pos; entry(file, false); add(file.data); }
  const start = pos;
  for (const file of records) entry(file, true);
  const directorySize = pos - start;
  u32(0x06054b50); u16(0); u16(0); u16(files.length); u16(files.length);
  u32(directorySize); u32(start); u16(0);
  requireMatch(pos === zip.length);
  return zip;
}

async function generate(source, op = "full") {
  const token = revision;
  const check = () => requireMatch(token === revision && source === stock &&
    op === operation && !blockedReason(), "确认条件已变更，已停止生成。");
  check();
  requireMatch(config.mode === "patch" && source.length === config.length && await sha(source) === config.source);
  check();
  const raw = $("operations").textContent;
  requireMatch(raw.length === config.operations.size &&
    await sha(new TextEncoder().encode(raw)) === config.operations.sha, "制卡补丁校验失败，请重新获取工具。");
  const plan = JSON.parse(raw), main = original(source);
  requireMatch(await sha(main) === config.plain, "原厂主程序解码校验失败。");
  check();
  const system = await makeProgram(main, plan.program);
  const parts = {};
  for (const name of ["boot", "app", "service", "metrics", "face", "han"]) {
    check();
    const item = plan.components[name];
    const data = await inflate(item.gzip);
    requireMatch(data.length === item.size && await sha(data) === item.sha);
    parts[name] = data;
  }
  check();
  const res = await makeResource(main, system, plan.defaults, parts);
  const man = await makeManifest(system, res, parts.han);
  const files = [parts.boot, man, res, system, parts.han, parts.app];
  for (const [i, item] of fullRelease.entries.entries()) {
    requireMatch(files[i].length === item.size && await sha(files[i]) === item.sha,
                 "生成的文件未通过校验 " + item.path);
  }
  check();
  if (op === "fresh") {
    const runtime = {};
    fullRelease.entries.forEach((item, i) => { runtime[item.path] = files[i]; });
    const set = freshSet(runtime);
    requireMatch(set.files.length === freshRelease.count && set.files.length === 136,
                 "全新卡文件数量不符，已取消下载。");
    const needed = 22 + set.entries.reduce((total, item) =>
      total + 76 + 2 * new TextEncoder().encode(item.path).length + item.size, 0);
    requireMatch(needed === freshRelease.size, "全新卡包长度不符，已取消下载。");
    const zip = makeZip(set.entries, set.files, freshRelease.size);
    requireMatch(await sha(zip) === freshRelease.sha, "全新卡预留包校验失败，已取消下载。");
    check();
    return new Blob([zip], {type:"application/zip"});
  }
  const zip = makeZip(fullRelease.entries, files, fullRelease.size);
  requireMatch(await sha(zip) === fullRelease.sha, "完整启动包校验失败，已取消下载。");
  check();
  return new Blob([zip], {type:"application/zip"});
}
