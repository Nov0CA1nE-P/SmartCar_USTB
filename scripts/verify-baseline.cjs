const fs = require('node:fs');
const path = require('node:path');
const crypto = require('node:crypto');
const root = path.resolve(__dirname, '..');
const manifest = JSON.parse(fs.readFileSync(path.join(root, 'docs/baseline-manifest.json'), 'utf8'));
const changed = [];
for (const file of manifest.copied_files) {
    const target = path.join(root, file.path);
    if (!fs.existsSync(target)) { changed.push({ path: file.path, reason: 'missing' }); continue; }
    const digest = crypto.createHash('sha256').update(fs.readFileSync(target)).digest('hex');
    if (digest !== file.sha256) changed.push({ path: file.path, reason: 'content differs from imported baseline' });
}
const expected = new Set(manifest.copied_files.filter(f => f.path.startsWith('firmware/')).map(f => f.path));
function walk(dir) {
    for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
        const full = path.join(dir, entry.name);
        if (entry.isDirectory()) walk(full);
        else {
            const relative = path.relative(root, full).split(path.sep).join('/');
            if (!expected.has(relative)) changed.push({ path: relative, reason: 'additional firmware file' });
        }
    }
}
if (fs.existsSync(path.join(root, 'firmware'))) walk(path.join(root, 'firmware'));
console.log(JSON.stringify({ checkedFiles: manifest.copied_files.length, firmwareFiles: expected.size, matchesImportedBaseline: changed.length === 0, changed }, null, 2));
if (changed.length) process.exitCode = 1;
