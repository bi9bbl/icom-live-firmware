const $ = id => document.getElementById(id);
const config = JSON.parse($("data").textContent);
const fullRelease = config.releases.full;
const freshRelease = config.releases.fresh;
const TARGET = (705 << 16) | 141;
const CAT_MAGIC = 0x31565352, PAGE_MAGIC = 0x50565352;
const PAGE_BYTES = 4632, CATALOG_BYTES = 284;
const CATALOG_NAMES = ["S705FFA.CFG", "S705FFB.CFG"];
const PAGE_NAMES = [];
for (let page = 0; page < 64; page++) {
  for (let side = 0; side < 2; side++) {
    PAGE_NAMES.push("S705" + page.toString(16).toUpperCase().padStart(2, "0") +
                    (side ? "B" : "A") + ".CFG");
  }
}
const RUNTIME_SYSTEM_NAMES = ["LIVE.MAN", "RES.BIN", "SYSTEM.BIN", "HAN.BIN"];
const EXPECTED_S705 = [...CATALOG_NAMES, ...PAGE_NAMES].map(name => "IC-705/SYSTEM/" + name);
const approvals = ["fullBackup", "recovery", "backup", "permission", "consent", "freshConsent"];
let stock = null, revision = 0, inputId = 0, reading = 0, busy = false;
let operation = "full";
let consentRevision = 0;
let target = null, targetId = 0, precheck = null;
const sha = async data => Array.from(new Uint8Array(await crypto.subtle.digest("SHA-256", data)),
                                    b => b.toString(16).padStart(2, "0")).join("");
function requireMatch(ok, msg = "数据校验不符，已停止。请核对版本并重新取得完整工具。") {
  if (!ok) throw new Error(msg);
}
function note(id, text, state = "") {
  $(id).textContent = text;
  $(id).className = "note " + state;
}
async function inflate(base64) {
  const bytes = Uint8Array.from(atob(base64), x => x.charCodeAt(0));
  const stream = new Blob([bytes]).stream().pipeThrough(new DecompressionStream("gzip"));
  return new Uint8Array(await new Response(stream).arrayBuffer());
}
// Fixed E141 container and 4 KiB LZSS window. Verify both the input and decoded image.
function original(source) {
  const block = new Uint8Array(0x1fa028), start = 100 + 0x10008;
  let prev = 155;
  for (let i = 100; i < start + block.length; ++i) {
    prev = source[i] ^ ((prev + i - 25) & 255);
    if (i >= start) block[i - start] = prev;
  }
  const out = new Uint8Array(0x3651a0), win = new Uint8Array(4096);
  let pos = 0, n = 0;
  function emit(v) {
    win[(0xfee + n) & 4095] = v;
    out[n++] = v;
  }
  while (n < out.length) {
    const flags = block[pos++];
    for (let bit = 1; bit <= 128 && n < out.length; bit *= 2) {
      requireMatch(pos < block.length);
      if (flags & bit) emit(block[pos++]);
      else {
        requireMatch(pos + 1 < block.length);
        const lo = block[pos++], hi = block[pos++], base = lo + ((hi & 240) << 4);
        for (let j = 0; j < (hi & 15) + 3 && n < out.length; ++j) emit(win[(base + j) & 4095]);
      }
    }
  }
  return out;
}

function stateSignature() {
  return [revision, operation, inputId, targetId, consentRevision].join(":");
}
function canonicalPath(path) {
  const parts = String(path).replace(/\\/g, "/").split("/").filter(Boolean);
  // Use the last occurrence so a card root itself named IC-705 still maps
  // IC-705/IC-705/SYSTEM/... to the same layout as a plain CARD/IC-705/....
  const at = parts.map(part => part.toUpperCase()).lastIndexOf("IC-705");
  return (at >= 0 ? parts.slice(at) : parts).join("/");
}
function precheckSelection(metas) {
  const runtime = new Set(fullRelease.entries.map(item => item.path));
  const runtimeSystem = new Set(RUNTIME_SYSTEM_NAMES.map(name => "IC-705/SYSTEM/" + name));
  const findings = [], seen = new Set();
  for (const meta of metas) {
    const path = canonicalPath(meta.path);
    if (seen.has(path)) { findings.push({kind: "duplicate", path}); continue; }
    seen.add(path);
    const parts = path.split("/"), name = parts[parts.length - 1], upper = name.toUpperCase();
    const inSystem = parts.some(part => part.toUpperCase() === "SYSTEM");
    const icomlive = parts.some(part => part.toUpperCase() === "ICOMLIVE");
    const settings = /^S705.*\.CFG$/.test(upper) || /^(?:S705|L705|L970)[0-9A-Z]*\.CFG$/.test(upper) ||
                     (inSystem && upper.endsWith(".CFG"));
    if (icomlive) findings.push({kind: "existing_icomlive", path});
    else if (settings) findings.push({kind: "existing_settings", path});
    else if (inSystem && !runtimeSystem.has(path)) findings.push({kind: "unexpected_system_file", path});
  }
  return {
    checked: metas.length,
    paths: [...seen],
    empty: metas.length === 0,
    findings,
    runtime: [...runtime].filter(path => seen.has(path))
  };
}
const PRECHECK_KINDS = {
  existing_settings: "已有设置或 CFG 文件",
  existing_icomlive: "ICOMLIVE 路径",
  unexpected_system_file: "SYSTEM 内意外文件",
  duplicate: "重复路径"
};
function readTarget() {
  const selected = Array.from($("cardTarget").files);
  // Allow the same folder to be selected again after a confirmation change.
  $("cardTarget").value = "";
  const metas = selected.map(file => ({
    path: file.webkitRelativePath || file.name,
    size: file.size
  }));
  ++revision;
  target = {id: ++targetId, metas, summary: precheckSelection(metas)};
  if (!target.summary.empty) $("blank").checked = false;
  precheck = {targetId: target.id, sig: stateSignature(), summary: target.summary};
  $("hash").textContent = "";
  note("result", "");
  update();
}

function renderPrecheck() {
  const summary = target?.summary;
  $("blankWrap").hidden = !summary?.empty;
  if (!summary) return note("precheck", "");
  if (summary.findings.length) {
    const issue = summary.findings[0];
    return note("precheck", PRECHECK_KINDS[issue.kind] + " · " + issue.path +
      "。请保留原卡。若已有可正常使用的 LIVE 设置，请选择升级已有卡。", "bad");
  }
  if (summary.empty && !$("blank").checked)
    return note("precheck", "未列出文件。请核对目标卡后完成空白卡确认。");
  if (precheck.sig !== stateSignature() || precheck.targetId !== targetId)
    return note("precheck", "确认状态已变更，请重新选择目标文件夹。");
  note("precheck", "未发现设置冲突。解压前请再次核对目标盘符。", "good");
}

function blockedReason() {
  if ($("device").value !== "open") return "请先确认设备符合第 1 步的要求。";
  if (!$("slots").checked) return "请先确认 A、B 两个槽位都是原厂固件。";
  if (!stock) return "请选择未修改的原厂 705E141.dat。";
  if (!$("fullBackup").checked) return "未确认本机全片备份和完整字库备份，禁止生成。";
  if (!$("recovery").checked) return "未确认独立恢复能力，禁止生成。";
  if (!$("backup").checked) return "请完成备份并确认可以返回原厂。";
  if (!$("permission").checked) return "未取得必要许可，请停止操作。";
  if (!$("consent").checked) return "请阅读并确认风险。";
  if (operation === "fresh") {
    if (!$("freshConsent").checked) return "请确认首次制卡的覆盖风险。";
    if (!target) return "请选择空白卡的目标文件夹。";
    if (target.summary.findings.length) return "预检未通过，已停止生成。";
    if (target.summary.empty && !$("blank").checked) return "请确认空白卡。";
    if (!precheck || precheck.sig !== stateSignature() || precheck.targetId !== targetId)
      return "请重新选择目标文件夹完成预检。";
  }
  return "";
}
function update() {
  renderPrecheck();
  const reason = blockedReason();
  $("generate").disabled = busy || !!reason;
  note("missing", busy || $("result").classList.contains("good") ? "" : reason);
}
function clearTarget() {
  target = null;
  precheck = null;
  ++targetId;
  $("blank").checked = false;
  $("cardTarget").value = "";
}
function invalidate() {
  ++revision;
  for (const id of approvals) $(id).checked = false;
  clearTarget();
  $("hash").textContent = "";
  note("result", "");
  update();
}
function consentChanged() {
  ++revision;
  ++consentRevision;
  $("hash").textContent = "";
  note("result", "");
  update();
}

function clearReview() {
  ++reading;
  $("bootdir").value = "";
  $("usedWrap").hidden = $("verifyMode").value === "fresh";
  if ($("usedWrap").hidden) $("used").checked = false;
  note("readback", "");
}
function reset() {
  clearReview();
  invalidate();
  const reason = {
    "": "网页无法识别电台，请按实际设备选择。",
    ab: "不支持 A/B 引导或其他改版，请勿直接迁移。",
    old: "仅适用于内置原厂 E1.41 的电台。",
    other: "日版、其他机型或引导不明的设备请勿使用。",
    factory: "请先使用上方“首次安装引导”。本页的 ZIP 不能用于 Firmware Update。",
    open: ""
  }[$("device").value];
  note("target", reason, reason && $("device").value ? "bad" : "");
}
function applyOperation() {
  const fresh = $("operation").value === "fresh";
  operation = fresh ? "fresh" : "full";
  for (const id of ["freshPanel", "freshAgree", "freshInfo", "freshStep"]) $(id).hidden = !fresh;
  for (const id of ["migration", "upgradeStep"]) $(id).hidden = fresh;
  $("generate").textContent = fresh ? "生成并下载新卡包" : "生成并下载升级包";
  $("verifyMode").value = fresh ? "fresh" : "legacy";
  $("used").checked = false;
  reset();
}
async function freshReadback(selected, token) {
  const findings = [], byPath = new Map();
  for (const file of selected) {
    const path = file.webkitRelativePath;
    if (byPath.has(path)) findings.push("重复路径 " + path);
    else byPath.set(path, file);
  }
  for (const item of fullRelease.entries) {
    const file = byPath.get(item.path);
    if (!file) { findings.push("缺少运行文件 " + item.path); continue; }
    if (file.size !== item.size) { findings.push("运行文件长度错误 " + item.path); continue; }
    let bytes;
    try {
      bytes = await file.arrayBuffer();
    } catch {
      findings.push("无法读取 " + item.path);
      continue;
    }
    if (token !== reading) return;
    if (await sha(bytes) !== item.sha) { findings.push("运行文件内容不匹配 " + item.path); continue; }
  }
  for (const path of EXPECTED_S705) {
    const file = byPath.get(path);
    if (!file) { findings.push("缺少预留文件 " + path); continue; }
    const catalog = path.endsWith("FFA.CFG") || path.endsWith("FFB.CFG");
    const want = catalog ? CATALOG_BYTES : PAGE_BYTES;
    if (file.size !== want) {
      findings.push((catalog ? "索引" : "页面") + "预留文件长度错误 " + path +
                    "（" + file.size + " B，应为 " + want + " B）");
    }
  }
  const expected = new Set([...EXPECTED_S705, ...fullRelease.entries.map(item => item.path)]);
  for (const file of selected) {
    const path = file.webkitRelativePath;
    const parts = path.split("/"), name = parts[parts.length - 1], upper = name.toUpperCase();
    const inSystem = path.startsWith("IC-705/SYSTEM/");
    if (parts.some(part => part.toUpperCase() === "ICOMLIVE")) {
      findings.push("发现 ICOMLIVE 路径 " + path);
    } else if (inSystem && !expected.has(path)) {
      if (upper.endsWith(".CFG")) findings.push("发现意外的设置文件 " + path);
      else findings.push("SYSTEM 内发现意外文件 " + path);
    } else if (!inSystem && (/^S705.*\.CFG$/.test(upper) || /^L705.*\.CFG$/.test(upper))) {
      findings.push("发现意外的设置文件 " + path);
    }
  }
  if (token !== reading) return;
  if (findings.length) {
    const unique = [...new Set(findings)];
    const shown = unique.slice(0, 6).join("；");
    const more = unique.length > 6 ? "；等共 " + unique.length + " 项" : "";
    note("readback", "新卡复核未通过：" + shown + more +
      "。请把完整 ZIP 解压到卡根目录；不要只复制部分文件，也不要继续启动不完整的卡。", "bad");
    return;
  }

  note("readback", "6 个运行文件校验通过，130 个配置文件名称和大小匹配。请安全弹出。", "good");
}
async function readback() {
  const token = ++reading;
  try {
    const selected = Array.from($("bootdir").files);
    // Let the same folder be checked again after a new copy.
    $("bootdir").value = "";
    requireMatch(selected.length && selected.every(f => f.webkitRelativePath.startsWith("IC-705/")),
                 "请选取卡根目录下的 IC-705 文件夹。");
    requireMatch(!selected.some(f => f.webkitRelativePath.toUpperCase().split("/").includes("ICOMLIVE")),
                 "发现旧版 IC-705/ICOMLIVE 或其他 ICOMLIVE 路径。请保留旧卡，用独立空白卡解压完整包。");
    requireMatch(selected.some(f => f.webkitRelativePath.startsWith("IC-705/SYSTEM/")),
                 "缺少 IC-705/SYSTEM 子目录。请将完整包解压到卡根目录。");
    requireMatch(selected.some(f => f.webkitRelativePath === "IC-705/SYSTEM/HAN.BIN"),
                 "缺少 IC-705/SYSTEM/HAN.BIN。请从完整包复制全部文件，保留原有 S705*.CFG。");
    let mode = $("verifyMode").value;
    if (mode === "auto") {
      const paths = new Set(selected.map(file => file.webkitRelativePath));
      mode = !$("used").checked && EXPECTED_S705.every(path => paths.has(path)) ? "fresh" : "legacy";
    }
    note("readback", mode === "fresh"
      ? "正在按新卡 136 个文件核对（不读取 CFG 内容）…"
      : "正在核对卡上的 " + fullRelease.entries.length + " 个文件…");
    if (mode === "fresh") {
      await freshReadback(selected, token);
      return;
    }
    for (const item of fullRelease.entries) {
      const files = selected.filter(f => f.webkitRelativePath === item.path);
      requireMatch(files.length === 1, "请检查目录层级和大写文件名 " + item.path);
      requireMatch(item.size === files[0].size, "文件长度错误 " + item.path);
      let bytes;
      try {
        bytes = await files[0].arrayBuffer();
      } catch {
        throw new Error("无法读取 " + item.path + "。请停止使用这张卡，保留原文件，换读卡器或换卡核对。");
      }
      if (token !== reading) return;
      const id = await sha(bytes);
      requireMatch(item.sha === id, "文件内容不匹配 " + item.path);
    }
    const paths = selected.map(f => f.webkitRelativePath.toUpperCase());
    const catalog = paths.some(path => /^IC-705\/SYSTEM\/S705FF[AB]\.CFG$/.test(path));
    const partial = !catalog && paths.some(path => /^IC-705\/SYSTEM\/S705.*\.CFG$/.test(path));
    const pages = paths.some(path => /^IC-705\/SYSTEM\/S705[0-3][0-9A-F][AB]\.CFG$/.test(path));
    const incomplete = $("used").checked && !(catalog && pages);

    if (token !== reading) return;
    if (incomplete || partial || (catalog && !pages)) {
      note("readback", "缺少设置索引或数据文件。请停止启动并保留原卡。", "bad");
    } else {
      note("readback", "6 个运行文件校验通过。" +
        (catalog ? "发现设置文件，未校验配置内容。请安全弹出。" :
          "未发现 LIVE 设置。若要保留原设置，请先核对备份。"), "good");
    }
  } catch (err) {
    if (token === reading) note("readback", err.message, "bad");
  }
}

function setup() {
  $("sha").textContent = config.source;
  $("offline").hidden = location.protocol === "file:";
  if (location.hash === "#fresh") $("operation").value = "fresh";
  $("operation").onchange = applyOperation;
  $("slots").checked = false;
  $("slots").onchange = reset;
  $("device").onchange = () => {
    $("slots").checked = false;
    reset();
  };
  $("cardTarget").onchange = readTarget;
  $("bootdir").onchange = readback;
  $("verifyMode").onchange = $("used").onchange = clearReview;
  for (const id of [...approvals, "blank"])
    $(id).onchange = consentChanged;
  $("source").onchange = async () => {
    const id = ++inputId, file = $("source").files[0];
    stock = null;
    reset();
    if (!file) return note("check", "尚未选择文件");
    note("check", "正在核对原厂文件…");
    try {
      requireMatch(file.size === config.length, "文件长度不符。请选择解压后的原厂 705E141.dat，日版和其他版本不适用。");
      const data = new Uint8Array(await file.arrayBuffer());
      requireMatch(await sha(data) === config.source, "SHA-256 不匹配，不能使用改版或损坏的文件。");
      if (id !== inputId) return;
      stock = data;
      note("check", "原厂 705E141.dat 已通过 SHA-256 校验", "good");
      update();
    } catch (err) {
      if (id === inputId) note("check", err.message, "bad");
    }
  };
  $("generate").onclick = async () => {
    if (busy || blockedReason()) return;
    const token = revision, op = operation;
    busy = true;
    $("hash").textContent = "";
    update();
    note("result", "正在本机生成并核对文件…");
    try {
      const file = await generate(stock, op);
      if (token !== revision || blockedReason()) return;
      const pinned = op === "fresh" ? freshRelease : fullRelease;
      const link = document.createElement("a");
      link.href = URL.createObjectURL(file);
      link.download = pinned.file;
      link.click();
      setTimeout(() => URL.revokeObjectURL(link.href), 30000);
      $("hash").textContent = "SHA-256  " + pinned.sha;
      note("result", "校验通过，已请求下载 " + pinned.file, "good");
    } catch (err) {
      if (token === revision) note("result", err.message, "bad");
    } finally {
      busy = false;
      const changed = token !== revision;
      $("fullBackup").checked = $("recovery").checked = $("consent").checked = false;
      // A new attempt needs fresh approvals and a new folder check.
      if (!changed) { ++revision; ++consentRevision; }
      if (changed) note("result", "输入已变更，本次下载已取消。");
      update();
    }
  };
  applyOperation();
  window.addEventListener("pageshow", event => {
    if (event.persisted) reset();
  });
  if (!globalThis.crypto?.subtle || !globalThis.DecompressionStream) {
    $("source").disabled = $("cardTarget").disabled = $("bootdir").disabled = true;
    note("check", "请用新版 Chrome 或 Edge 在本地打开此文件，或使用 HTTPS。", "bad");
  }
}
setup();
