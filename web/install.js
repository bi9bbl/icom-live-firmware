const $ = id => document.getElementById(id);
const spec = JSON.parse($("data").textContent);
const sha = async data => Array.from(new Uint8Array(await crypto.subtle.digest("SHA-256", data)),
                                    x => x.toString(16).padStart(2, "0")).join("");
let stock = null, fileId = 0, reviewId = 0, revision = 0, busy = false;
const approvals = ["fullBackup", "recovery", "backup", "permission", "consent"];
function note(id, text, state = "") {
  $(id).className = "note " + state;
  $(id).textContent = text;
}
function reason() {
  if ($("device").value !== "factory") return "仅适用于原厂引导的国际版 IC-705 E1.41。";
  if (!$("slots").checked) return "请确认 A、B 两槽均为原厂固件。";
  if (!stock) return "请先通过原厂 DAT 校验。";
  if (!$("fullBackup").checked) return "未确认本机全片备份和完整字库备份，禁止生成。";
  if (!$("recovery").checked) return "未确认独立恢复能力，禁止生成。";
  if (approvals.some(id => !$(id).checked)) return "请完成备份、授权及风险确认。";
  return "";
}
function update() {
  $("generate").disabled = busy || !!reason();
  note("missing", busy || $("result").textContent ? "" : reason());
}
function reset(clear = true) {
  revision++;
  if (clear) approvals.forEach(id => $(id).checked = false);
  note("result", "");
  update();
}
$("device").onchange = () => {
  $("slots").checked = false;
  note("target", $("device").value === "open" ? "已安装标准引导，请返回 SD 制卡页。" :
    $("device").value === "other" ? "不支持此设备，请停止操作。" : "");
  reset();
};
$("slots").onchange = () => reset();
approvals.forEach(id => $(id).onchange = () => reset(false));
$("source").onchange = async () => {
  const id = ++fileId, file = $("source").files[0];
  stock = null;
  reset();
  if (!file) return note("check", "");
  note("check", "正在本机核对原厂文件…");
  try {
    const data = file.size === spec.length && new Uint8Array(await file.arrayBuffer());
    if (!data || await sha(data) !== spec.source) throw Error();
    if (id !== fileId) return;
    stock = data;
    note("check", "原厂 705E141.dat 校验通过。", "good");
    update();
  } catch {
    if (id === fileId) note("check", "原厂文件校验失败，请检查机型、地区和版本。", "bad");
  }
};
$("generate").onclick = async () => {
  if (busy || reason()) return;
  busy = true;
  const token = revision, source = stock;
  update();
  note("result", "正在生成并校验首次安装包…");
  try {
    if (source.length !== spec.length || await sha(source) !== spec.source) throw Error();
    if (token !== revision || reason()) return;
    const zip = Uint8Array.from(atob(spec.delta), ch => ch.charCodeAt(0));
    const stream = new Blob([zip]).stream().pipeThrough(new DecompressionStream("gzip"));
    const delta = new Uint8Array(await new Response(stream).arrayBuffer());
    if (delta.length !== 65536 + 16) throw Error();
    if (token !== revision || reason()) return;
    const output = source.slice();
    // Only the bootstrap and its enclosing section's integrity field can change.
    for (let i = 0; i < 65536; i++) output[100+i] ^= delta[i];
    for (let i = 0; i < 16; i++) output[0x9c0064+i] ^= delta[65536+i];
    if (await sha(output) !== spec.sha) throw Error();
    if (token !== revision || reason()) return;
    const a = document.createElement("a");
    a.href = URL.createObjectURL(new Blob([output], {type:"application/octet-stream"}));
    a.download = spec.file;
    a.click();
    setTimeout(() => URL.revokeObjectURL(a.href), 30000);
    note("result", "705SDB41.dat 校验通过，已请求下载。写卡后请复核。", "good");
  } catch {
    if (token === revision) note("result", "生成或校验失败，已停止下载。请勿刷写。", "bad");
  } finally {
    busy = false;
    if (token !== revision) note("result", "输入或确认已变更，已取消下载。");
    $("fullBackup").checked = $("recovery").checked = $("consent").checked = false;
    update();
  }
};
$("verify").onchange = async () => {
  const id = ++reviewId, file = $("verify").files[0];
  $("verify").value = "";
  note("readback", "正在复核…");
  try {
    if (file?.name !== spec.file || file.size !== spec.length ||
        await sha(await file.arrayBuffer()) !== spec.sha) throw Error();
    if (id === reviewId) note("readback", "首次安装包文件名及内容匹配。", "good");
  } catch {
    if (id === reviewId) note("readback", "文件名或内容不符，或无法读取。请勿刷写。", "bad");
  }
};
$("offline").hidden = location.protocol === "file:";
$("hash").textContent = spec.sha;
$("slots").checked = false;
reset();
window.addEventListener("pageshow", event => {
  if (event.persisted) reset();
});
if (!globalThis.crypto?.subtle || !globalThis.DecompressionStream) {
  $("source").disabled = $("verify").disabled = true;
  note("check", "请使用新版 Chrome 或 Edge，通过 HTTPS 或本地文件打开。", "bad");
}
