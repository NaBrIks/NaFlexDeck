// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
import {readFile, writeFile, readdir} from 'node:fs/promises';
import {encodeProject, decodeProject} from '../managed_components/nacboruiforlvgl/packages/project-codec/index.js';
import {offlineCapabilities} from '../managed_components/nacboruiforlvgl/packages/screen-codec/index.js';
import {isDeepStrictEqual} from 'node:util';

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
const extensions = [];
for (const component of ['audio_meter','audio_fader','font_sample']) {
  const extension = JSON.parse(await readFile(new URL(`../src/ui/${component}.catalog.json`, import.meta.url), 'utf8'));
  const nativeCatalog = (await readFile(new URL(`../src/${component}_widget.cpp`, import.meta.url), 'utf8'))
    .match(/R"catalog\((.*?)\)catalog"/su)?.[1];
  if (!nativeCatalog || !isDeepStrictEqual(JSON.parse(nativeCatalog), extension.contract))
    throw new Error(`${component} compiler and runtime catalogs differ`);
  extensions.push(extension);
}
const baseCapabilities = offlineCapabilities();
const resources = [{name:'obs_14',type:'const lv_font_t *'}, {name:'obs_20',type:'const lv_font_t *'},
  {name:'obs_digits_32',type:'const lv_font_t *'}, {name:'montserrat_20',type:'const lv_font_t *'},
  ...(await readdir(new URL('../src/ui/tabler/',import.meta.url))).filter(name=>name.endsWith('.svg'))
    .map(name=>({name:'tabler.'+name.slice(0,-4),type:'const void *'}))];
const capabilities = {...baseCapabilities, extensions, resources,
  availableWidgets:[...baseCapabilities.availableWidgets, ...extensions.map(extension => extension.id)]};
const bytes = encodeProject(project, capabilities);
decodeProject(bytes, capabilities);
if (bytes.length > 98304) throw new Error(`NaSDeck project is ${bytes.length} bytes; maximum is 96 KiB`);
await writeFile(output, bytes);
console.log(`${Object.keys(project.screens).length} screen(s), ${bytes.length} CBOR bytes`);
