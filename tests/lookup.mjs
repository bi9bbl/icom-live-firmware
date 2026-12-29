/** Check spelling selection and candidate pages. */
import assert from "node:assert/strict";
import {createRequire} from "node:module";
import {resolve} from "node:path";
import {pathToFileURL} from "node:url";

const require = createRequire(import.meta.url);
const {chromium} = require(process.env.PLAYWRIGHT_CORE || "playwright-core");
const browser = await chromium.launch({
  executablePath: process.env.CHROME_PATH, channel: process.env.CHROME_PATH ? undefined : "chrome",
  headless: true
});
try {
  const page = await browser.newPage({viewport: {width: 360, height: 740}, offline: true});
  const errors = [];
  page.on("pageerror", error => errors.push(error.message));
  await page.goto(pathToFileURL(resolve("dist/lookup.html")).href);
  const check = async (query, keys) => {
    await page.fill("#query", query);
    assert.deepEqual(await page.locator("article").evaluateAll(nodes =>
      nodes.map(row => Array.from(row.querySelectorAll("kbd"), k => k.textContent).join(""))), keys);
    assert(await page.evaluate(() => document.documentElement.scrollWidth <= innerWidth));
  };
  const bo = "26\u2192";
  await check("26", []);
  assert.equal(await page.locator("main summary").count(), 6);
  assert((await page.locator("main summary").nth(1).textContent()).startsWith("BO"));
  await check("\u4e2d\u6ce2", ["9466426ENT", "92\u2192\u2192\u219213"]);
  await check("\u53d1\u6ce2\u53f0", ["328ENT", "3226824ENT"]);
  await check("\u62e8", [bo+"101"]);
  await check("bo", []);
  assert.equal(await page.locator("main summary").count(), 1);
  await check("<img>", []);
  assert.equal(await page.locator("img").count(), 0);
  assert.deepEqual(errors, []);
  console.log("PASS offline lookup RC2, spelling order, paging and 360px layout");
} finally {
  await browser.close();
}
