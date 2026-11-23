module.exports = {
  branches: ["main"],
  plugins: [
    "@semantic-release/commit-analyzer",
    "@semantic-release/release-notes-generator",
    "./scripts/prepare-release.cjs",
    ["@semantic-release/git", {
      assets: ["src/version.h"],
      message: "chore(release): ${nextRelease.version} [skip ci]",
    }],
    ["@semantic-release/github", {
      assets: ["build/iGame-68K.lha"],
      successCommentCondition: false,
      failCommentCondition: false,
      releasedLabels: false,
    }],
  ],
};
