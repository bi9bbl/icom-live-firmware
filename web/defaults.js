// Reconstruct the E141 synthetic first-use profile from the verified stock main.
// The caller checks the full image digest before packing any settings pages.
function makeDefaults(main, plan) {
  function check(ok) {
    if (!ok) throw new Error("Invalid E141 first-use recipe");
  }
  check(ArrayBuffer.isView(main) && main.BYTES_PER_ELEMENT === 1 && main.length === 0x3651a0);
  check(plan && typeof plan === "object");
  const data = new Uint8Array(0x40000), occupied = new Uint8Array(0x3fb60);
  const words = new DataView(data.buffer);

  function rows(list, count, size) {
    check(Array.isArray(list) && list.length === count);
    for (const row of list) {
      check(Array.isArray(row) && row.length === size);
      for (const n of row) check(Number.isSafeInteger(n) && n >= 0);
    }
    return list;
  }
  function claim(at, n) {
    // No writes to protected board records or duplicate fields.
    check(n > 0 && at <= occupied.length - n && !occupied.subarray(at, at + n).some(Boolean));
    occupied.fill(1, at, at + n);
  }

  // Empty groups and the ordinary-channel free list. No per-radio input.
  const groups = 0x355c0, links = groups + 19 * 100;
  claim(groups, 19 * 100 + 2 * 500);
  for (let i = 0; i < 100; ++i) {
    const at = groups + 19 * i;
    data[at] = i === 99 ? 255 : i + 1;
    words.setUint16(at + 1, 0xffff, true);
    data.fill(32, at + 3, at + 19);
  }
  for (let i = 0; i < 500; ++i) words.setUint16(links + 2 * i, i === 499 ? 65535 : i + 1, true);

  for (const [at, source, size] of rows(plan.copy, 337, 3)) {
    check(source <= main.length - size);
    claim(at, size);
    data.set(main.subarray(source, source + size), at);
  }
  for (const [at, value, count, width] of rows(plan.fill, 205, 4)) {
    check((width === 1 || width === 2) && value < 2 ** (8 * width));
    claim(at, count * width);
    if (width === 1) data.fill(value, at, at + count);
    else for (let i = 0; i < count; ++i) words.setUint16(at + 2 * i, value, true);
  }

  // Map each factory symbol ID through the two 94-entry APRS alphabets.
  const symbols = 0x336e0c;
  for (const [at, source] of rows(plan.symbols, 7, 2)) {
    check(source <= main.length - 2);
    claim(at, 2);
    const id = main[source] | (main[source + 1] << 8);
    let i = 0;
    while (i < 188 && main[symbols + 12 * i + 8] !== id) ++i;
    check(i < 188);
    data[at] = i < 94 ? 47 : 92;
    data[at + 1] = 33 + i % 94;
  }
  return data;
}
