import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import test from 'node:test';
import { fileURLToPath, pathToFileURL } from 'node:url';

const root = path.resolve(
  path.dirname(fileURLToPath(import.meta.url)),
  '..'
);
const plugins = JSON.parse(
  fs.readFileSync(path.join(root, 'protocol/plugins.json'), 'utf8')
).plugins;
const rootVersion = JSON.parse(
  fs.readFileSync(path.join(root, 'version.json'), 'utf8')
).version;
const pluginPackageDirs = fs
  .readdirSync(path.join(root, 'packages'), { withFileTypes: true })
  .filter(
    (entry) =>
      entry.isDirectory() && entry.name.startsWith('kasumi-plugin-')
  )
  .map((entry) => entry.name)
  .sort();

test('framework plugins and plugin packages are one-to-one', () => {
  const manifestPackages = new Set(
    Object.values(plugins).map((plugin) => plugin.frontendPackage)
  );
  for (const directory of pluginPackageDirs) {
    assert.ok(
      manifestPackages.has(directory),
      `${directory} is not declared by any framework plugin`
    );
  }
  for (const [id, plugin] of Object.entries(plugins)) {
    if (plugin.frontendPackage === 'kasumi-bridge') {
      continue;
    }
    assert.ok(
      pluginPackageDirs.includes(plugin.frontendPackage),
      `plugin ${id} is missing package ${plugin.frontendPackage}`
    );
  }
});

test('plugin commands are exposed by the frontend bridge', () => {
  const apiDirectory = path.join(root, 'frontend/src/api');
  const sources = [
    ...fs
      .readdirSync(apiDirectory)
      .filter((name) => name.endsWith('.ts'))
      .map((name) => fs.readFileSync(path.join(apiDirectory, name), 'utf8')),
    fs.readFileSync(path.join(root, 'frontend/src/bridge/ksm.ts'), 'utf8')
  ].join('\n');
  for (const [id, plugin] of Object.entries(plugins)) {
    for (const command of plugin.commands) {
      assert.ok(
        sources.includes(`'${command}'`) || sources.includes(`"${command}"`),
        `plugin ${id} command ${command} has no frontend entry`
      );
    }
  }
});

for (const [id, plugin] of Object.entries(plugins)) {
  test(`plugin ${id} follows framework plugin conventions`, async () => {
    if (id !== 'core') {
      assert.ok(
        fs.existsSync(path.join(root, 'frontend/src/api', `${id}.ts`)),
        `plugin ${id} must have one frontend API module`
      );
    }
    if (plugin.frontendPackage === 'kasumi-bridge') {
      return;
    }

    const packageRoot = path.join(root, 'packages', plugin.frontendPackage);
    const manifest = JSON.parse(
      fs.readFileSync(path.join(packageRoot, 'package.json'), 'utf8')
    );
    assert.equal(manifest.name, plugin.frontendPackage);
    assert.equal(manifest.version, rootVersion);
    assert.ok(
      fs.existsSync(path.join(packageRoot, 'README.md')),
      `plugin ${id} package README is missing`
    );

    const source = fs.readFileSync(
      path.join(packageRoot, 'src/index.ts'),
      'utf8'
    );
    assert.match(
      source,
      new RegExp(`PLUGIN_ID\\s*=\\s*['"]${id}['"]`),
      `plugin ${id} PLUGIN_ID drifted`
    );
    assert.match(
      source,
      /from\s+['"]kasumi-bridge\//,
      `plugin ${id} must re-export its bridge subpath`
    );

    const bridgeModule = await import(
      pathToFileURL(
        path.join(root, 'packages/kasumi-bridge/dist/api', `${id}.js`)
      ).href
    );
    const pluginModule = await import(
      pathToFileURL(path.join(packageRoot, 'dist/index.js')).href
    );
    assert.equal(pluginModule.PLUGIN_ID, id);
    const bridgeFunctions = Object.entries(bridgeModule)
      .filter(([, value]) => typeof value === 'function')
      .map(([name]) => name);
    assert.ok(
      bridgeFunctions.length > 0,
      `plugin ${id} bridge API exports no callable methods`
    );
    for (const name of bridgeFunctions) {
      assert.equal(
        typeof pluginModule[name],
        'function',
        `plugin ${id} package must export ${name}`
      );
    }
    const allowed = new Set(['PLUGIN_ID', ...bridgeFunctions]);
    for (const name of Object.keys(pluginModule)) {
      assert.ok(
        allowed.has(name),
        `plugin ${id} package exposes unexpected export ${name}`
      );
    }
  });
}
