#!/usr/bin/env node
const fs = require("node:fs");
const path = require("node:path");
const vm = require("node:vm");

const root = path.resolve(__dirname, "..");
const sandbox = { window: {} };
vm.runInNewContext(
  fs.readFileSync(path.join(root, "docs/interview-showcase/data.js"), "utf8"),
  sandbox
);

const refs = [];
for (const module of sandbox.window.SHOWCASE_DATA.modules) {
  for (const ref of module.codeRefs || []) refs.push({ ...ref, owner: module.id });
}
for (const ref of sandbox.window.SHOWCASE_DATA.vscodeStops) refs.push({ ...ref, owner: "vscodeStops" });

const errors = [];
for (const ref of refs) {
  const file = path.resolve(root, ref.file);
  if (!file.startsWith(root + path.sep) || !fs.existsSync(file)) {
    errors.push(`${ref.owner}: missing or unsafe path ${ref.file}`);
    continue;
  }
  const contents = fs.readFileSync(file, "utf8");
  const lines = contents.split(/\r?\n/);
  if (ref.startLine < 1 || ref.endLine > lines.length || ref.startLine > ref.endLine) {
    errors.push(`${ref.owner}: invalid lines ${ref.file}:${ref.startLine}-${ref.endLine} (file has ${lines.length})`);
  }
  if (ref.keyword && !contents.includes(ref.keyword)) {
    errors.push(`${ref.owner}: missing search keyword ${ref.keyword} in ${ref.file}`);
  }
}

if (errors.length) {
  console.error(errors.join("\n"));
  process.exitCode = 1;
} else {
  console.log(`PASS: ${refs.length} showcase source references resolve to files and valid line ranges.`);
}
