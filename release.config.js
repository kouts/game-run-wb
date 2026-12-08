import { fileURLToPath } from "node:url";
import { dirname } from "node:path";
import { readProductConfig } from "./scripts/product-config.js";

const root = dirname(fileURLToPath(import.meta.url));
const { fileStem } = readProductConfig(root);

export default {
  branches: ["main"],
  plugins: [
    "@semantic-release/commit-analyzer",
    "@semantic-release/release-notes-generator",
    "./scripts/prepare-release.js",
    ["@semantic-release/git", {
      assets: ["src/version.h"],
      message: "chore(release): ${nextRelease.version} [skip ci]",
    }],
    ["@semantic-release/github", {
      assets: [`build/${fileStem}.lha`],
      successCommentCondition: false,
      failCommentCondition: false,
      releasedLabels: false,
    }],
  ],
};
