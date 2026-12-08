import { execFileSync } from "node:child_process";
import { readFileSync, statSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { readProductConfig } from "./product-config.js";

export function prepare(_config, { cwd, nextRelease }) {
  const { version } = nextRelease;
  const semanticVersion = /^(?:0|[1-9]\d*)(?:\.(?:0|[1-9]\d*)){2}$/.exec(version);
  if (!semanticVersion || semanticVersion[0] !== version) {
    throw new Error(`Expected a MAJOR.MINOR.PATCH release version, got ${version}`);
  }

  const headerPath = join(cwd, "src/version.h");
  const header = readFileSync(headerPath, "utf8");
  const definition = /^([\t ]*#[\t ]*define[\t ]+APP_VERSION\b)([^\r\n]*)/gm;
  const matches = [...header.matchAll(definition)];
  if (matches.length !== 1 || !/^[\t ]+"[0-9]+\.[0-9]+\.[0-9]+"[\t ]*$/.test(matches[0][2])) {
    throw new Error("Expected exactly one APP_VERSION string in src/version.h");
  }

  writeFileSync(headerPath, header.replace(definition, (_, prefix) => `${prefix} "${version}"`));
  execFileSync("make", ["package"], { cwd, stdio: "inherit" });

  const { fileStem } = readProductConfig(cwd);
  const archive = statSync(join(cwd, `build/${fileStem}.lha`));
  if (!archive.isFile() || archive.size === 0) {
    throw new Error(`Expected a nonempty build/${fileStem}.lha from make package`);
  }
}
