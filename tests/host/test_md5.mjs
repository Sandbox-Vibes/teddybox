import { md5 } from "../../teddycloud-plugin/teddybox/md5.js";
import { createHash, randomBytes } from "crypto";
let bad = 0;
for (const n of [0, 1, 55, 56, 63, 64, 65, 1000, 4096, 100003, 1 << 20]) {
  const b = new Uint8Array(randomBytes(n));
  if (md5(b) !== createHash("md5").update(b).digest("hex")) { bad++; console.log("FAIL", n); }
}
const big = new Uint8Array(randomBytes(8 << 20)); const t = Date.now();
const ok = md5(big) === createHash("md5").update(big).digest("hex");
console.log(bad || !ok ? "md5 FAILED" : "md5 ok, 8 MB in " + (Date.now() - t) + " ms");
