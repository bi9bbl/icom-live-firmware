/** Exercise both entry paths without mounting a card or flashing a radio. */
import assert from "node:assert/strict";
import {createHash} from "node:crypto";
import {readFile} from "node:fs/promises";
import {createRequire} from "node:module";
import {resolve} from "node:path";
import {pathToFileURL} from "node:url";

const require = createRequire(import.meta.url);
const {chromium} = require(process.env.PLAYWRIGHT_CORE || "playwright-core");
const stock = process.argv[2];
assert(stock, "Supply the path to an authorized original E141 DAT.");
const host = process.env.LIVE_PAGES;
const root = host || pathToFileURL(resolve("dist/index.html")).href;
const profile = JSON.parse(await readFile("patch/profile.json"));
const spec = JSON.parse(await readFile("patch/installer.json"));
const digest = bytes => createHash("sha256").update(bytes).digest("hex");
const browser = await chromium.launch({executablePath:process.env.CHROME_PATH,
  channel:process.env.CHROME_PATH ? undefined : "chrome", headless:true});
const files = ["index.html", "install.html", "lookup.html"];
const allowed = new Map([[root, "index.html"], ...files.map(name => [new URL(name, root).href, name])]);
const failures = [];
try {
  const context = await browser.newContext({serviceWorkers:"block", acceptDownloads:true,
    offline:!host, viewport:{width:1280,height:900}});
  await context.route("**/*", async route => {
    const request = route.request();
    const name = allowed.get(request.url());
    if (!name || request.method() !== "GET") {
      failures.push(request.url());
      return route.abort();
    }
    if (!host) return route.continue();
    const response = await route.fetch({maxRedirects:0});
    if (response.status() !== 200 ||
        !(await response.body()).equals(await readFile(resolve("dist",name)))) {
      failures.push("Unexpected deployed bytes for "+name);
      return route.abort();
    }
    return route.fulfill({response});
  });
  const page = await context.newPage();
  page.setDefaultTimeout(15000);
  let downloads = 0;
  page.on("download",()=>downloads++);
  page.on("pageerror",e=>failures.push(e.message));
  page.on("websocket",()=>failures.push("unexpected WebSocket"));
  const blocked = async () => assert(await page.isDisabled("#generate"));
  const prerequisites = ["fullBackup", "recovery"];
  const approvals = [...prerequisites, "backup", "permission", "consent"];
  const accept = async () => {
    for (const id of approvals) await page.check("#"+id);
  };
  async function recoveryChecks(fresh = false) {
    const count = downloads;
    if (!fresh) {
      await page.evaluate(()=>window.dispatchEvent(new PageTransitionEvent("pageshow",{persisted:true})));
      await blocked();
      for (const id of prerequisites) assert(!(await page.isChecked("#"+id)));
      await accept();
    }
    const precheck = async () => {
      if (fresh) await page.evaluate(()=>document.querySelector("#cardTarget")
        .dispatchEvent(new Event("change")));
    };
    for (const id of prerequisites) {
      assert(await page.isEnabled("#generate"));
      await page.uncheck("#"+id);
      await precheck();
      await blocked();
      assert((await page.textContent("#missing")).length);
      await page.evaluate(()=>document.querySelector("#generate").onclick());
      assert.equal(downloads, count);
      await page.check("#"+id);
      if (fresh) await blocked();
      await precheck();
      assert(await page.isEnabled("#generate"));
      // Cancel after the async handler starts, even if the user immediately rechecks.
      await page.evaluate(async id=>{
        const pending = document.querySelector("#generate").onclick();
        if (!busy) throw Error("generation did not start");
        document.getElementById(id).click();
        document.getElementById(id).click();
        await pending;
      },id);
      assert.equal(downloads,count);
      await blocked();
      await accept();
      await precheck();
    }
    assert(await page.isEnabled("#generate"));
  }
  const download = async (name, hash) => {
    const pending = page.waitForEvent("download");
    await page.click("#generate");
    const file = await pending;
    assert.equal(file.suggestedFilename(),name);
    const bytes = await readFile(await file.path());
    assert.equal(digest(bytes),hash);
    for (const id of prerequisites) assert(!(await page.isChecked("#"+id)));
    console.log("PASS",name,bytes.length,hash);
    return {file,bytes};
  };
  await page.goto(root);
  await page.selectOption("#device","factory");
  await blocked();
  await page.click("#firstInstall");
  await page.waitForSelector("#verify");
  assert.equal(await page.locator("#operation").count(),0);
  for (const width of [320,365,768,1280]) {
    await page.setViewportSize({width,height:850});
    assert(await page.evaluate(()=>document.documentElement.scrollWidth<=innerWidth));
  }
  const original = await readFile(stock);
  assert.equal(digest(original),profile.source);
  const invalid = Buffer.from(original);
  invalid[invalid.length-1] ^= 1;
  const input = (name,buffer) => ({name,buffer,mimeType:"application/octet-stream"});
  await page.selectOption("#device","factory");
  await page.check("#slots");
  await page.setInputFiles("#source",input("705E141.dat",invalid));
  await page.waitForSelector("#check.bad");
  await accept();
  await blocked();
  await page.setInputFiles("#source",stock);
  await page.waitForSelector("#check.good");
  for (const device of ["open","other",""]) {
    await page.selectOption("#device",device);
    await page.check("#slots");
    await accept();
    await blocked();
  }
  await page.selectOption("#device","factory");
  await accept();
  await blocked();
  await page.check("#slots");
  for (const id of approvals) {
    await blocked();
    await page.check("#"+id);
  }
  await page.evaluate(()=>{
    document.querySelector("#generate").click();
    document.querySelector("#consent").click();
  });
  await page.waitForFunction(()=>!busy);
  assert.equal(downloads,0);
  await blocked();
  await accept();
  await recoveryChecks();
  const {bytes} = await download(spec.file,spec.sha);
  assert.equal(bytes.length,original.length);
  for (const [start,end] of [[0,100],[65636,0x9c0064],[0x9c0074,original.length]]) {
    assert(bytes.subarray(start,end).equals(original.subarray(start,end)));
  }
  assert(!bytes.subarray(100,65636).equals(original.subarray(100,65636)));
  await page.setInputFiles("#verify",input(spec.file,original));
  await page.waitForSelector("#readback.bad");
  await page.setInputFiles("#verify",input(spec.file,bytes));
  await page.waitForSelector("#readback.good");
  await page.setInputFiles("#source",input(spec.file,bytes));
  await page.waitForSelector("#check.bad");
  await blocked();
  await page.click("#next");
  await page.waitForSelector("#freshInfo:visible");
  assert.equal(await page.inputValue("#operation"),"fresh");
  await page.selectOption("#device","open");
  await page.check("#slots");
  await page.setInputFiles("#source",input(spec.file,bytes));
  await page.waitForSelector("#check.bad");
  await blocked();
  await page.setInputFiles("#source",stock);
  await page.waitForSelector("#check.good");
  await accept();
  await page.check("#freshConsent");
  await blocked();
  await page.evaluate(()=>{
    const folder = document.querySelector("#cardTarget");
    folder.files = new DataTransfer().files;
    folder.dispatchEvent(new Event("change",{bubbles:true}));
  });
  await page.check("#blank");
  await blocked();
  await page.evaluate(()=>document.querySelector("#cardTarget").dispatchEvent(new Event("change")));
  await recoveryChecks(true);
  await download(profile.releases.fresh.file,profile.releases.fresh.sha);
  await page.selectOption("#operation","full");
  await accept();
  await recoveryChecks();
  await download(profile.releases.full.file,profile.releases.full.sha);
  await page.click('a[href="./lookup.html"]');
  await page.waitForSelector("article kbd");
  assert.equal(downloads,3);
  assert.deepEqual(failures,[]);
  console.log("PASS full backup and independent recovery required, stale approvals rejected for all three outputs");
  console.log("PASS",host || "offline","installer, fresh card, upgrade and lookup");
} finally {
  await browser.close();
}
