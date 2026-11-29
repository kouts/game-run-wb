import { execFileSync } from "node:child_process";
import { join } from "node:path";

export function readProductConfig(cwd) {
  const [displayName, fileStem] = JSON.parse(execFileSync("python3", [
    join(cwd, "scripts/build-catalog.py"), "identity", "--config", join(cwd, "config/product.mk"),
  ], { encoding: "utf8" }));
  return { displayName, fileStem };
}
