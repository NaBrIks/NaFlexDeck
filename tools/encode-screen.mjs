// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
import {readFile, writeFile} from 'node:fs/promises';
import {encodeProject, decodeProject} from '../managed_components/nacboruiforlvgl/packages/project-codec/index.js';

const source = process.argv[2] ?? new URL('../src/ui/project.json', import.meta.url);
const output = process.argv[3] ?? new URL('../src/ui/project.cbor', import.meta.url);
const profilePath = process.argv[4];
const project = JSON.parse(await readFile(source, 'utf8'));
if (profilePath) {
  const {keys} = JSON.parse(await readFile(profilePath, 'utf8'));
  const used = new Set();
  function setLabels(node) {
    const action = node.events?.find(event => event.action === 'dock.press');
    if (action) {
      const key = action.args.literal;
      const text = keys[key]?.label;
      const label = node.children?.find(child => child.id === key + '-label');
      if (!label || typeof text !== 'string' || !text.trim() || /[\r\n\x00]/u.test(text) ||
          Buffer.byteLength(text) > 80) throw new Error(`Invalid button label for ${key}`);
      label.props.text = text;
      used.add(key);
    }
    for (const child of node.children ?? []) setLabels(child);
  }
  for (const screen of Object.values(project.screens)) setLabels(screen.root);
  if (Object.keys(keys).some(key => !used.has(key))) throw new Error('Profile has keys missing from the project');
}
const bytes = encodeProject(project);
decodeProject(bytes);
if (bytes.length > 24576) throw new Error('NaSDeck project exceeds 24 KiB');
await writeFile(output, bytes);
console.log(`${Object.keys(project.screens).length} screen(s), ${bytes.length} CBOR bytes`);
