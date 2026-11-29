import { readFileSync } from "node:fs";
import { join } from "node:path";

export function readProductConfig(cwd) {
  const config = readFileSync(join(cwd, "config/product.mk"), "utf8");
  const values = {};
  for (const line of config.split(/\r?\n/)) {
    const match = /^\s*APP_(DISPLAY_NAME|FILE_STEM)\s*:=\s*(.*?)\s*$/.exec(line);
    if (match) values[match[1]] = match[2];
  }
  const { DISPLAY_NAME, FILE_STEM } = values;
  if (!DISPLAY_NAME || !FILE_STEM || /[\\/\0]/.test(FILE_STEM)) {
    throw new Error("Expected APP_DISPLAY_NAME and a filename-safe APP_FILE_STEM in config/product.mk");
  }
  return { displayName: DISPLAY_NAME, fileStem: FILE_STEM };
}
