// prints install_plan.js's boot choices as "slot:ok|reason" per slot, for test_install.py
import { readFileSync } from "fs";
import { bootChoices, Stop } from "../../teddycloud-plugin/teddybox/install_plan.js";
try {
  console.log(bootChoices(new Uint8Array(readFileSync(process.argv[2]))).map((c) => c.slot + ":" + (c.ok ? "ok" : c.why)).join(" "));
} catch (e) {
  console.log(e instanceof Stop ? "STOP" : "ERROR " + e.message);
}
