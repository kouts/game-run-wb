const { execFileSync } = require("node:child_process");
const { readFileSync, statSync, writeFileSync } = require("node:fs");
const { join } = require("node:path");

exports.prepare = function prepare(_config, { cwd, nextRelease }) {
  const { version } = nextRelease;
  const parts = /^(0|[1-9]\d*)\.(0|[1-9]\d*)\.(0|[1-9]\d*)$/.exec(version);
  if (!parts) {
    throw new Error(`Expected a MAJOR.MINOR.PATCH release version, got ${version}`);
  }

  const headerPath = join(cwd, "src/version.h");
  let header = readFileSync(headerPath, "utf8");
  const macros = ["MAJOR_VERS", "MINOR_VERS", "PATCH_VERS"];
  for (const [index, macro] of macros.entries()) {
    const definition = new RegExp(`^([\\t ]*#[\\t ]*define[\\t ]+${macro}\\b)([^\\r\\n]*)`, "gm");
    const matches = [...header.matchAll(definition)];
    const value = matches.length === 1 && /^([\t ]+)\d+([\t ]*)$/.exec(matches[0][2]);
    if (!value) {
      throw new Error(`Expected exactly one numeric definition of ${macro} in src/version.h`);
    }
    header = header.replace(definition, `$1${value[1]}${parts[index + 1]}${value[2]}`);
  }

  writeFileSync(headerPath, header);
  execFileSync("make", ["package"], { cwd, stdio: "inherit" });

  const archive = statSync(join(cwd, "build/iGame-68K.lha"));
  if (!archive.isFile() || archive.size === 0) {
    throw new Error("Expected a nonempty build/iGame-68K.lha from make package");
  }
};
