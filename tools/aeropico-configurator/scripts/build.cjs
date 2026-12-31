// Produce an offline Chromium/Web Serial distribution. Keep the same CSP as
// Electron. The source index determines JS execution order and local assets.
const fs = require("node:fs");
const path = require("node:path");
const vm = require("node:vm");
const root = path.resolve(__dirname, "..");
const renderer = path.join(root, "src/renderer");
const out = path.join(root, "output/web");
fs.mkdirSync(out, { recursive: true });
const read = file => fs.readFileSync(path.join(renderer, file), "utf8");
const scripts = [];
let index = read("index.html").replace(/<script src="\.\/([\w.-]+\.js)"><\/script>/g, (_, file) => {
  scripts.push(read(file));
  return scripts.length === 1 ? '<script src="./configurator.js"></script>' : "";
});
if (!scripts.length) throw new Error("No renderer entry points");
const bundle = scripts.join("\n;\n");
new vm.Script(bundle, { filename: "configurator.js" });
fs.writeFileSync(path.join(out, "configurator.js"), bundle);
fs.copyFileSync(path.join(renderer, "styles.css"), path.join(out, "styles.css"));
fs.cpSync(path.join(root, "assets"), path.join(out, "assets"), { recursive: true });
index = index.replaceAll("../../assets/", "./assets/");
for (const [, url] of index.matchAll(/(?:href|src)="(\.\/[^"]+)"/g)) {
  if (!fs.existsSync(path.join(out, url))) throw new Error("Missing asset " + url);
}
fs.writeFileSync(path.join(out, "index.html"), index);
console.log("Built output/web/index.html (" + scripts.length + " scripts)");
