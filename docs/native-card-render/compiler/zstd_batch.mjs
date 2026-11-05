// Batch zstd decompressor used by dump_bundle.py.
// Python on this machine has no zstandard module, but Node 22 ships zlib.zstdDecompressSync.
// Usage: node zstd_batch.mjs <bundle-dir>
// Reads <bundle-dir>/_zstd_jobs.json = [ [srcRel, dstRel], ... ]
// A file is decompressed only when it starts with the zstd magic; otherwise it is copied as-is.

import fs from 'node:fs';
import path from 'node:path';
import zlib from 'node:zlib';

const root = process.argv[2];
if (!root) {
  console.error('usage: node zstd_batch.mjs <bundle-dir>');
  process.exit(2);
}
const jobs = JSON.parse(fs.readFileSync(path.join(root, '_zstd_jobs.json'), 'utf8'));
const ZSTD_MAGIC = Buffer.from('28b52ffd', 'hex');
let unpacked = 0;
for (const [srcRel, dstRel] of jobs) {
  const src = path.join(root, srcRel);
  const dst = path.join(root, dstRel);
  fs.mkdirSync(path.dirname(dst), { recursive: true });
  const raw = fs.readFileSync(src);
  const isZstd = raw.length >= 4 && raw.subarray(0, 4).equals(ZSTD_MAGIC);
  const out = isZstd ? zlib.zstdDecompressSync(raw) : raw;
  fs.writeFileSync(dst, out);
  if (isZstd) unpacked++;
}
console.log(`zstd_batch: ${jobs.length} files written, ${unpacked} decompressed`);
