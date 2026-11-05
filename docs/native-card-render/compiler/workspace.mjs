// Locates the workspace root (the directory that holds anki-desktop/) without
// hard-coding a relative depth. The compiler lives in anki-qt/docs/native-
// card-render/compiler, but it must keep working if the tree is moved or
// vendored into another checkout.

import fs from 'node:fs';
import path from 'node:path';

/**
 * @param {string} startDir directory to start searching from
 * @param {string} marker  relative path that identifies the workspace root
 * @returns {string} the workspace root
 */
export function findWorkspaceRoot(startDir, marker = path.join('anki-desktop', 'package.json')) {
  let dir = path.resolve(startDir);
  for (let depth = 0; depth < 12; depth += 1) {
    if (fs.existsSync(path.join(dir, marker))) {
      return dir;
    }
    const parent = path.dirname(dir);
    if (parent === dir) {
      break;
    }
    dir = parent;
  }
  throw new Error(
    `cannot locate the workspace root: no ${marker} found above ${startDir}`,
  );
}
