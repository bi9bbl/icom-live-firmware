/** Local Chromium test. Local files, synthetic folder entries and a loopback server. */
import assert from "node:assert/strict";
import {createHash} from "node:crypto";
import {createServer} from "node:http";
import {readFile, readdir} from "node:fs/promises";
import {createRequire} from "node:module";
import {dirname, resolve} from "node:path";
import {fileURLToPath, pathToFileURL} from "node:url";

const root = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const base = resolve(root, "dist");
const profile = JSON.parse(await readFile(resolve(root, "patch/profile.json")));
const path = resolve(base, "index.html");
const url = pathToFileURL(path).href;
assert(process.argv[2], "Supply the path to an authorized original E141 DAT outside the repository.");
const dat = resolve(process.argv[2]);
const digest = bytes => createHash("sha256").update(bytes).digest("hex");
const require = createRequire(import.meta.url);
const {chromium} = require(process.env.PLAYWRIGHT_CORE || "playwright-core");
const browser = await chromium.launch({
  executablePath: process.env.CHROME_PATH, channel: process.env.CHROME_PATH ? undefined : "chrome",
  headless: true, args: ["--disable-background-networking", "--disable-component-update"]
});
const failures = [];
let downloads = 0;

function layout(archive) {
  const files = [];
  for (let i = 0; archive.readUInt32LE(i) === 0x04034b50;) {
    assert.equal(archive.readUInt16LE(i+8), 0);
    assert.equal(archive.readUInt16LE(i+6) & 8, 0);
    const nameEnd = i+30+archive.readUInt16LE(i+26);
    const name = archive.toString("utf8", i+30, nameEnd);
    const start = nameEnd+archive.readUInt16LE(i+28);
    i = start+archive.readUInt32LE(i+18);
    files.push({name, start, end:i});
  }
  return files;
}

try {
  const context = await browser.newContext({acceptDownloads:true, serviceWorkers:"block",
                                           offline:true, viewport:{width:365, height:780}});
  const page = await context.newPage();
  page.setDefaultTimeout(30000);
  await context.route("**/*", route => route.request().url() === url ? route.continue() : route.abort());
  context.on("request", r => { if (r.url() !== url) failures.push(r.url()); });
  page.on("websocket", () => failures.push("unexpected websocket"));
  page.on("pageerror", e => failures.push(e.message));
  page.on("download", () => downloads++);
  assert.deepEqual((await readdir(dirname(path))).sort(), ["index.html", "install.html", "lookup.html"]);
  const expectedHtml = digest(await readFile(path));
  await page.goto(url);
  const config = JSON.parse(await page.textContent("#data"));
  assert.equal(config.mode, "patch");
  assert.deepEqual(config, profile);
  assert.equal(await page.locator("input[type=file]:not([webkitdirectory])").count(), 1);
  const data = await page.textContent("#operations");
  assert.equal(digest(data), profile.operations.sha);
  const ops = JSON.parse(data);
  assert.deepEqual(Object.keys(ops).sort(), ["components","defaults","program"]);
  assert.deepEqual(Object.keys(ops.components).sort(), ["app","boot","face","han","metrics","service"]);
  const version = profile.version.split(" ").at(-1);
  assert.ok((await page.textContent("#risk")).includes(version));
  assert.match(await page.textContent("#risk"), /FAT32.*\u65ad\u7535/);
  assert(await page.isVisible("label:has(#slots)"));
  assert.match(await page.textContent("#migration"), /S705\*\.CFG.*\u5f55\u97f3/);
  assert.equal(await page.locator("#risk li:visible").count(), 5);
  assert.match(await page.textContent("#install"), /POWER.*LIVE 1\.41/s);
  assert(await page.isVisible("#upgradeStep"));
  assert(await page.isHidden("#freshStep"));
  assert.equal(await page.inputValue("#verifyMode"), "legacy");
  assert(await page.isHidden("#offline"));
  for (const width of [320, 768, 1280, 365]) {
    await page.setViewportSize({width, height:780});
    assert(await page.evaluate(() => document.documentElement.scrollWidth <= innerWidth));
  }
  await page.evaluate(() => {
    window.cfgReads = 0;
    for (const method of ["arrayBuffer","text","stream","slice"]) {
      const fn = File.prototype[method];
      File.prototype[method] = function(...args) {
        if (/\.cfg$/i.test(this.name)) {
          ++window.cfgReads;
          throw Error("settings content requested");
        }
        return fn.apply(this,args);
      };
    }
    const create = URL.createObjectURL;
    URL.createObjectURL = blob => { window.archive = blob; return create.call(URL,blob); };
  });
  async function folder(selector, files) {
    await page.evaluate(({selector,files}) => {
      const transfer = new DataTransfer();
      for (const {name,start,end} of files) {
        const body = start === undefined ? new Uint8Array(end || 1) : window.archive.slice(start,end);
        const file = new File([body],name.split("/").at(-1));
        Object.defineProperty(file,"webkitRelativePath",{value:name});
        transfer.items.add(file);
      }
      const input = document.querySelector(selector);
      input.files = transfer.files;
      input.dispatchEvent(new Event("change",{bubbles:true}));
    }, {selector,files});
  }
  async function blocked() { assert(await page.isDisabled("#generate")); }
  async function accept() {
    await page.check("#fullBackup");
    await page.check("#recovery");
    await page.check("#backup");
    await page.check("#permission");
    await page.check("#consent");
  }
  async function generate(key) {
    const expected = "IC705-E141-"+version+"-"+key+".zip";
    const started = page.waitForEvent("download");
    await page.click("#generate");
    const file = await started.catch(async err=>{
      throw new Error(await page.textContent("#result"), {cause:err});
    });
    assert.equal(file.suggestedFilename(),expected);
    const bytes = await readFile(await file.path());
    assert.equal(digest(bytes),profile.releases[key].sha);
    assert.equal(bytes.length, profile.releases[key].size);
    const files = layout(bytes);
    assert.equal(files.length,key === "fresh" ? 136 : 6);
    assert.equal(files.filter(x=>x.name.endsWith(".CFG")).length,key === "fresh" ? 130 : 0);
    assert(!files.some(x=>x.name.endsWith(".LOG") || x.name.toLowerCase().endsWith(".dat")));
    assert(await page.evaluate(()=>document.documentElement.scrollWidth <= innerWidth));
    console.log(key,files.length,profile.releases[key].sha);
    return files;
  }
  assert.equal(await page.inputValue("#operation"),"full");
  await blocked();
  await page.selectOption("#device","open");
  await page.check("#slots");
  const bad = await readFile(dat);
  assert.equal(digest(bad),config.source);
  bad[bad.length-1] ^= 1;
  for (const buffer of [bad.subarray(0,128),bad]) {
    await page.setInputFiles("#source",{name:"705E141.dat",mimeType:"application/octet-stream",buffer});
    await page.waitForSelector("#check.bad");
    await accept();
    await blocked();
  }
  await page.setInputFiles("#source",dat);
  await page.waitForSelector("#check.good");
  for (const device of ["factory","ab","old","other",""]) {
    await page.selectOption("#device",device);
    await accept();
    await blocked();
  }
  await page.selectOption("#device","open");
  assert(!(await page.isChecked("#consent")));
  assert(!(await page.isChecked("#slots")));
  await accept();
  await blocked();
  await page.check("#slots");
  assert(!(await page.isChecked("#consent")));
  assert(!(await page.isChecked("#fullBackup")));
  assert(!(await page.isChecked("#recovery")));
  await page.check("#fullBackup");
  await page.check("#recovery");
  await page.check("#backup");
  await blocked();
  await page.check("#consent");
  await blocked();
  await page.uncheck("#consent");
  await page.check("#permission");
  await blocked();
  await page.check("#consent");
  // Revoke consent while the operation is in flight. No Blob should be delivered.
  await page.evaluate(()=>{
    document.querySelector("#generate").click();
    document.querySelector("#consent").click();
  });
  await page.waitForFunction(()=>!busy);
  assert.equal(downloads,0);
  await blocked();
  await accept();
  await page.uncheck("#slots");
  await blocked();
  assert(!(await page.isChecked("#permission")));
  await page.check("#slots");
  await accept();
  const full = await generate("full");
  await folder("#bootdir",full);
  await page.waitForSelector("#readback.good");
  await page.check("#used");
  await folder("#bootdir",full);
  await page.waitForSelector("#readback.bad");
  await folder("#bootdir",[...full, {name:"IC-705/SYSTEM/S705FFA.CFG"}, {name:"IC-705/SYSTEM/S70500A.CFG"}]);
  await page.waitForSelector("#readback.good");
  await page.selectOption("#operation","fresh");
  assert(await page.isHidden("#upgradeStep"));
  assert(await page.isVisible("#freshStep"));
  assert(await page.isVisible("#freshInfo"));
  assert.equal(await page.inputValue("#verifyMode"), "fresh");
  assert(!(await page.isChecked("#fullBackup")));
  assert(!(await page.isChecked("#recovery")));
  assert(!(await page.isChecked("#backup")));
  assert(!(await page.isChecked("#permission")));
  assert(!(await page.isChecked("#consent")));
  assert(!(await page.isChecked("#freshConsent")));
  await blocked();
  await accept();
  const empty=[{name:"CARD/README.TXT"}];
  await folder("#cardTarget",empty);
  await blocked();
  await page.check("#freshConsent");
  await blocked();
  for (const name of ["CARD/IC-705/SYSTEM/S705FFA.CFG","CARD/IC-705/system/s70537b.cfg",
                       "IC-705/SYSTEM/L70500A.CFG","IC-705/ICOMLIVE/a","IC-705/SYSTEM/extra"]) {
    await folder("#cardTarget",[{name}]);
    await blocked();
  }
  await folder("#cardTarget",[]);
  await blocked();
  await page.check("#blank");
  await blocked();
  await folder("#cardTarget",[]);
  assert(await page.isEnabled("#generate"));
  await page.uncheck("#slots");
  await blocked();
  assert(!(await page.isChecked("#freshConsent")));
  await page.check("#slots");
  await accept();
  await page.check("#freshConsent");
  await blocked();
  await folder("#cardTarget",empty);
  const fresh = await generate("fresh");
  await page.selectOption("#verifyMode","fresh");
  await folder("#bootdir",fresh);
  await page.waitForSelector("#readback.good");
  await folder("#bootdir",fresh.slice(1));
  await page.waitForSelector("#readback.bad");
  await folder("#bootdir",fresh.map(x=>x.name.endsWith("APP.BIN") ? {name:x.name,end:x.end-x.start} : x));
  await page.waitForFunction(()=>document.querySelector("#readback").textContent.includes("APP.BIN") &&
    document.querySelector("#readback").classList.contains("bad"));
  assert.equal(await page.evaluate(()=>window.cfgReads),0);
  assert.equal(downloads,2);
  assert.deepEqual(failures,[]);
  const hosted = await browser.newContext({acceptDownloads:true, serviceWorkers:"block"});
  const prefix = "/icom-live-firmware/";
  const requests = [];
  const html = await readFile(path);
  const server = createServer((req,res) => {
    if (req.url === "/favicon.ico") return res.writeHead(204).end();
    requests.push(req.url);
    if (req.url !== prefix && req.url !== prefix+"index.html") return res.writeHead(404).end();
    res.writeHead(200,{"Content-Type":"text/html; charset=utf-8","Cache-Control":"no-store"});
    res.end(html);
  });
  await new Promise((ok,fail) => server.on("error",fail).listen(0,"127.0.0.1",ok));
  try {
    const origin = "http://127.0.0.1:"+server.address().port+prefix;
    const site = await hosted.newPage();
    site.setDefaultTimeout(10000);
    await site.goto(origin);
    assert(await site.isVisible("#offline"));
    assert(await site.isDisabled("#generate"));
    const saving = site.waitForEvent("download");
    await site.click("#offline");
    const saved = await saving;
    assert.equal(digest(await readFile(await saved.path())), expectedHtml);
    assert.deepEqual(requests, [prefix, prefix+"index.html"]);
    console.log("PASS loopback site preview and offline HTML download");
  } finally {
    await hosted.close();
    server.close();
  }
  console.log("PASS offline IC-705 card maker, both archives, consent, rejection, readback, no CFG reads");
} finally {
  await browser.close();
}
