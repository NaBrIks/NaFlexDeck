// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
import {readFile, writeFile, readdir} from 'node:fs/promises';
import {encodeProject, decodeProject} from '../managed_components/nacboruiforlvgl/packages/project-codec/index.js';
import {offlineCapabilities} from '../managed_components/nacboruiforlvgl/packages/screen-codec/index.js';
import {isDeepStrictEqual} from 'node:util';
import {encode} from '../managed_components/nacboruiforlvgl/node_modules/cborg/cborg.js';
import {createHash} from 'node:crypto';

const source = process.argv[2] ?? new URL('../src/ui/project.json', import.meta.url);
const output = process.argv[3] ?? new URL('../src/ui/project.cbor', import.meta.url);
const profilePath = process.argv[4];
const project = JSON.parse(await readFile(source, 'utf8'));
const palette = JSON.parse(await readFile(process.env.NAFLEXDECK_PALETTE ?? new URL('../src/ui/palette.json', import.meta.url), 'utf8'));
if (palette.schemes.join(',') !== 'dark,light,cream,emerald') throw new Error('Invalid panel color schemes');
const roles = Object.entries(palette.roles);
const hexColor = /^#[0-9a-f]{6}$/u;
const roleTokens = new Map();
for (const [role, colors] of roles) {
  const token = 0x010000 | createHash('sha256').update(role).digest().readUInt16BE();
  if (!/^[a-zA-Z][a-zA-Z0-9]*$/u.test(role) ||
      palette.schemes.some(scheme => !hexColor.test(colors[scheme] ?? '')) || [...roleTokens.values()].includes(token))
    throw new Error(`Invalid or ambiguous palette role ${role}`);
  roleTokens.set(role, token);
}
function resolvePalette(value, tokens) {
  if (Array.isArray(value)) return value.map(item => resolvePalette(item, tokens));
  if (!value || typeof value !== 'object') return value;
  const colorProperty = /(?:^|_)(?:color|recolor)$/u;
  return Object.fromEntries(Object.entries(value).map(([key, item]) => {
    if (!colorProperty.test(key) || typeof item !== 'string') return [key, resolvePalette(item, tokens)];
    if (item.startsWith('$')) {
      const role = palette.roles[item.slice(1)];
      if (!role) throw new Error(`Unknown palette role ${item}`);
      return [key, tokens ? '#' + roleTokens.get(item.slice(1)).toString(16).padStart(6, '0') : role.dark];
    }
    if (process.argv[2] === undefined && hexColor.test(item))
      throw new Error(`Use a palette role for ${key}=${item}`);
    return [key, item];
  }));
}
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
  {name:'panel-palette',type:'const lv_style_t *'},
  ...(await readdir(new URL('../src/ui/tabler/',import.meta.url))).filter(name=>name.endsWith('.svg'))
    .map(name=>({name:'tabler.'+name.slice(0,-4),type:'const void *'})),
  ...(await readdir(new URL('../src/ui/chat-icons/',import.meta.url))).filter(name=>name.endsWith('.svg'))
    .map(name=>({name:'chat.'+name.slice(0,-4),type:'const void *'}))];
const capabilities = {...baseCapabilities, extensions, resources,
  availableWidgets:[...baseCapabilities.availableWidgets, ...extensions.map(extension => extension.id)]};
const materialized = resolvePalette(project, true);
const bytes = encodeProject(materialized, capabilities);
decodeProject(bytes, capabilities);
if (bytes.length > 131072) throw new Error(`NaFlexDeck project is ${bytes.length} bytes; maximum is 128 KiB`);
await writeFile(output, bytes);
const table = roles.map(([role, colors]) => [roleTokens.get(role), ...palette.schemes.map(scheme => parseInt(colors[scheme].slice(1), 16))])
  .sort(([a], [b]) => a - b);
if (process.env.NAFLEXDECK_PACKAGE) {
  const entries = [process.env.NAFLEXDECK_STUDIO_SCREEN ?? 'console', process.env.NAFLEXDECK_DESK_SCREEN ?? 'desk'];
  if (entries.some(name => !Object.hasOwn(project.screens, name))) throw new Error('Missing profile entry screen');
  await writeFile(process.env.NAFLEXDECK_PACKAGE, encode([1, bytes, table, ...entries]));
}
if (process.argv[2] === undefined) {
  const schemes = palette.schemes.map(JSON.stringify).join(', ');
  const colors = table.map(row => `\t{${row.map(color => '0x' + color.toString(16).padStart(6, '0')).join(', ')}},`);
  const tokens = roles.map(([role]) => `inline constexpr uint32_t ${role} = 0x${roleTokens.get(role).toString(16).padStart(6, '0')};`);
  const native = `// Generated by tools/encode-screen.mjs from ui/palette.json.\n#pragma once\n\n` +
    `#include <array>\n#include <cstdint>\n#include <string_view>\n\nnamespace naflexdeck::palette_tokens\n{\n${tokens.join('\n')}\n}\n\n` +
    `namespace naflexdeck::palette_detail\n{\ninline constexpr std::string_view scheme_names[] = {${schemes}};\n` +
    `inline constexpr std::array<uint32_t, ${palette.schemes.length + 1}> role_colors[] = {\n${colors.join('\n')}\n};\n}\n`;
  await writeFile(new URL('../src/ui/palette.generated.hpp', import.meta.url), native);
  await writeFile(new URL('../src/ui/obs.json', import.meta.url), JSON.stringify(resolvePalette(project, false), null, 2) + '\n');
}
console.log(`${Object.keys(project.screens).length} screen(s), ${bytes.length} CBOR bytes`);
