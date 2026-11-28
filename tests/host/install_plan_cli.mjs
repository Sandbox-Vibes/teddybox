// prints the slot install_plan.js picks (or STOP), and checks the otadata it builds
import { readFileSync } from "fs";
import { plan, makeOtadata, bootedSlot, Stop, OTADATA_OFFSET } from "../../teddycloud-plugin/teddybox/install_plan.js";
const f = new Uint8Array(readFileSync(process.argv[2]));
const tb = new Uint8Array(readFileSync(process.argv[3]));
try {
  const p = plan(f, tb);
  const od = makeOtadata(f, p.slot);
  const g = f.slice();
  g.set(od, OTADATA_OFFSET);
  if (bootedSlot(g) !== p.slot) throw new Error("otadata does not boot ota_" + p.slot);
  if (process.argv[4]) {
    /* compare with make_otadata.py's output */
    const py = new Uint8Array(readFileSync(process.argv[4]));
    if (py.length !== od.length || py.some((b, i) => b !== od[i])) throw new Error("otadata differs from make_otadata.py");
  }
  console.log(p.slot);
} catch (e) {
  if (e instanceof Stop) console.log("STOP");
  else { console.log("ERROR " + e.message); process.exit(2); }
}
