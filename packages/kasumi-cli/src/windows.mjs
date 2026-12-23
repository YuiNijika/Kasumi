import {
  copyFile,
  cp,
  link,
  mkdir,
  readFile,
  readdir,
  realpath,
  rm,
  stat,
  writeFile
} from 'node:fs/promises';
import { constants } from 'node:fs';
import { createHash } from 'node:crypto';
import { spawnSync } from 'node:child_process';
import { homedir } from 'node:os';
import { fileURLToPath } from 'node:url';
import path from 'node:path';
import { createZipArchive } from './archive.mjs';
import {
  applicationOutputDirectory,
  packageOutputDirectory
} from './output.mjs';
import {
  exists,
  findCommand,
  run,
  spawnLongRunning,
  terminateProcessTree,
  waitForProcessExit,
  waitForProcessSpawn
} from './process.mjs';
import { resolveProjectIcon } from './icons.mjs';

export async function stageWindowsResources(projectRoot, config, targetDirectory) {
  const entries = Array.isArray(config.resources) ? config.resources : [];
  if (entries.length === 0) {
    return [];
  }
  await mkdir(targetDirectory, { recursive: true });
  const staged = [];
  for (const entry of entries) {
    const source = path.resolve(projectRoot, entry);
    if (!(await exists(source))) {
      throw new Error(`Windows resource was not found: ${entry}`);
    }
    const destination = path.join(targetDirectory, path.basename(source));
    const info = await stat(source);
    if (info.isDirectory()) {
      await rm(destination, { recursive: true, force: true });
      await cp(source, destination, { recursive: true });
    } else {
      await copyFile(source, destination);
    }
    staged.push(path.basename(source));
  }
  return staged;
}

export async function buildWindows(projectRoot, config, options = {}) {
  const sdkDirectory = path.join(projectRoot, 'vendor', 'windows', 'kasumi');
  if (!(await exists(path.join(sdkDirectory, 'lib', 'cmake', 'Kasumi', 'KasumiConfig.cmake')))) {
    throw new Error(
      'Windows SDK is missing. Re-run create-kasumi with SDK download enabled.'
    );
  }
  const visualStudio = await visualStudioEnvironment();
  const cmake = findCommand('cmake') ?? visualStudio?.cmake;
  if (!cmake) {
    throw new Error('CMake is required for Windows builds.');
  }
  const buildDirectory = windowsBuildDirectory(projectRoot, options);
  const supportsDevMode = await supportsWindowsDevMode(projectRoot);
  const manifestMode = await exists(
    path.join(projectRoot, 'windows', 'vcpkg.json')
  );
  await resetManifestModeMismatch(buildDirectory, manifestMode);
  const windowIcon = await resolveProjectIcon(
    projectRoot,
    config.icons?.window,
    '.ico',
    'configuration.icons.window'
  );
  const trayIcon = await resolveProjectIcon(
    projectRoot,
    config.icons?.tray,
    '.ico',
    'configuration.icons.tray'
  );
  const args = [
    '-S',
    path.join(projectRoot, 'windows'),
    '-B',
    buildDirectory,
    '-DCMAKE_BUILD_TYPE=Release',
    '-DCMAKE_DEPENDS_USE_COMPILER=OFF',
    `-DCMAKE_PREFIX_PATH=${sdkDirectory}`,
    `-DKASUMI_APP_PACKAGE_NAME=${config.packageName}`,
    `-DKASUMI_APP_VERSION=${config.version}`,
    `-DKASUMI_APP_COMMANDS=${config.commands.join(',')}`,
    `-DKASUMI_FRAMEWORK_PLUGINS=${(config.frameworkPlugins ?? []).join(',')}`,
    `-DKASUMI_APP_PLUGINS=${(config.appPlugins ?? []).join(',')}`,
    `-DKASUMI_APP_PERMISSIONS=${config.permissions.join(',')}`,
    `-DKASUMI_SHELL_ALLOWED_ORIGINS=${config.shell.allowedOrigins.join(',')}`,
    `-DKASUMI_HTTP_ALLOWED_ORIGINS=${config.http.allowedOrigins.join(',')}`,
    `-DKASUMI_WINDOW_DECORATIONS=${config.decorations === false ? 'OFF' : 'ON'}`,
    `-DKASUMI_WINDOW_BACKGROUND_COLOR=${(config.window.backgroundColor ?? '').replace(/^#/, '')}`,
    `-DKASUMI_WINDOW_WIDTH=${config.window.width ?? 1080}`,
    `-DKASUMI_WINDOW_HEIGHT=${config.window.height ?? 720}`,
    `-DKASUMI_WINDOW_MIN_WIDTH=${config.window.minWidth ?? 320}`,
    `-DKASUMI_WINDOW_MIN_HEIGHT=${config.window.minHeight ?? 240}`,
    `-DKASUMI_WINDOW_MAX_WIDTH=${config.window.maxWidth ?? 0}`,
    `-DKASUMI_WINDOW_MAX_HEIGHT=${config.window.maxHeight ?? 0}`,
    `-DKASUMI_WINDOW_RESIZABLE=${config.window.resizable === false ? 'OFF' : 'ON'}`,
    `-DKASUMI_ERROR_PAGE_BACKGROUND_COLOR=${(config.errorPage?.backgroundColor ?? '').replace(/^#/, '')}`,
    `-DKASUMI_ERROR_PAGE_CARD_COLOR=${(config.errorPage?.cardColor ?? '').replace(/^#/, '')}`,
    `-DKASUMI_ERROR_PAGE_BORDER_COLOR=${(config.errorPage?.borderColor ?? '').replace(/^#/, '')}`,
    `-DKASUMI_ERROR_PAGE_TEXT_COLOR=${(config.errorPage?.textColor ?? '').replace(/^#/, '')}`,
    `-DKASUMI_ERROR_PAGE_MUTED_TEXT_COLOR=${(config.errorPage?.mutedTextColor ?? '').replace(/^#/, '')}`,
    `-DKASUMI_ERROR_PAGE_ACCENT_COLOR=${(config.errorPage?.accentColor ?? '').replace(/^#/, '')}`,
    `-DKASUMI_ERROR_PAGE_ERROR_COLOR=${(config.errorPage?.errorColor ?? '').replace(/^#/, '')}`,
    `-DKASUMI_ERROR_PAGE_TITLE=${config.errorPage?.title ?? ''}`,
    `-DKASUMI_ERROR_PAGE_HINT=${config.errorPage?.hint ?? ''}`,
    `-DKASUMI_LOADING_BACKGROUND_COLOR=${(config.loading?.backgroundColor ?? '').replace(/^#/, '')}`,
    `-DKASUMI_LOADING_CARD_COLOR=${(config.loading?.cardColor ?? '').replace(/^#/, '')}`,
    `-DKASUMI_LOADING_BORDER_COLOR=${(config.loading?.borderColor ?? '').replace(/^#/, '')}`,
    `-DKASUMI_LOADING_TEXT_COLOR=${(config.loading?.textColor ?? '').replace(/^#/, '')}`,
    `-DKASUMI_LOADING_MUTED_TEXT_COLOR=${(config.loading?.mutedTextColor ?? '').replace(/^#/, '')}`,
    `-DKASUMI_LOADING_ACCENT_COLOR=${(config.loading?.accentColor ?? '').replace(/^#/, '')}`,
    `-DKASUMI_LOADING_BRAND_TEXT=${config.loading?.brandText ?? ''}`,
    `-DKASUMI_LOADING_EYEBROW=${config.loading?.eyebrow ?? ''}`,
    `-DKASUMI_LOADING_TITLE=${config.loading?.title ?? ''}`,
    `-DKASUMI_LOADING_MESSAGE=${config.loading?.message ?? ''}`,
    `-DKASUMI_LOADING_HINT=${config.loading?.hint ?? ''}`,
    `-DKASUMI_CRASH_ENABLED=${config.crash?.enabled === false ? 'OFF' : 'ON'}`,
    `-DKASUMI_CRASH_DIALOG=${config.crash?.dialog === false ? 'OFF' : 'ON'}`,
    `-DKASUMI_CRASH_STACK_TRACE=${config.crash?.stackTrace === false ? 'OFF' : 'ON'}`,
    `-DKASUMI_CRPC_ENABLED=${config.cRPC?.enabled ? 'ON' : 'OFF'}`,
    `-DKASUMI_CRPC_BASE_URL=${config.cRPC?.baseUrl ?? ''}`,
    `-DKASUMI_CRPC_KEY=${config.cRPC?.key ?? ''}`,
    `-DKASUMI_EXTERNAL_WEB=${options.externalWeb ? 'ON' : 'OFF'}`,
    `-DKASUMI_BUNDLE_WEBVIEW2_LOADER=${options.bundleWebview2Loader ? 'ON' : 'OFF'}`
  ];
  if (supportsDevMode) {
    args.push(`-DKASUMI_DEV_MODE=${options.devMode ? 'ON' : 'OFF'}`);
  }
  args.push(`-DKASUMI_APP_ICON=${cmakePath(windowIcon)}`);
  args.push(`-DKASUMI_TRAY_ICON=${cmakePath(trayIcon)}`);
  if (
    visualStudio &&
    !process.env.CMAKE_GENERATOR &&
    !(await hasCMakeCache(buildDirectory))
  ) {
    args.push('-G', 'Ninja');
    args.push(`-DCMAKE_MAKE_PROGRAM=${visualStudio.ninja}`);
  }
  const toolchain = await findVcpkgToolchain(visualStudio);
  if (!toolchain) {
    throw new Error(
      'vcpkg toolchain was not found. Install the Visual Studio vcpkg component or set VCPKG_ROOT.'
    );
  }
  const vcpkgEnvironment = await createVcpkgEnvironment(projectRoot, {
    vcpkgToolchain: toolchain
  });
  args.push(`-DCMAKE_TOOLCHAIN_FILE=${toolchain}`);
  args.push(`-DVCPKG_MANIFEST_MODE=${manifestMode ? 'ON' : 'OFF'}`);
  args.push(`-DVCPKG_INSTALLED_DIR=${vcpkgEnvironment.installed}`);
  args.push(
    `-DVCPKG_TARGET_TRIPLET=${
      options.bundleWebview2Loader ? 'x64-windows' : 'x64-windows-static-md'
    }`
  );
  await configureWindows(
    projectRoot,
    cmake,
    args,
    buildDirectory,
    visualStudio,
    vcpkgEnvironment
  );
  await runCMake(
    cmake,
    ['--build', buildDirectory, '--config', 'Release'],
    projectRoot,
    visualStudio,
    vcpkgEnvironment
  );

  const executable = await findWindowsExecutable(buildDirectory);
  if (options.devMode) {
    await stageWindowsResources(projectRoot, config, path.dirname(executable));
    return executable;
  }
  const outputDirectory = applicationOutputDirectory(projectRoot, 'windows');
  await mkdir(outputDirectory, { recursive: true });
  const output = path.join(outputDirectory, `${config.packageName}.exe`);
  await copyFile(executable, output);
  if (options.bundleWebview2Loader) {
    const loader = path.join(path.dirname(executable), 'WebView2Loader.dll');
    if (await exists(loader)) {
      await copyFile(loader, path.join(outputDirectory, 'WebView2Loader.dll'));
    }
  } else {
    await rm(path.join(outputDirectory, 'WebView2Loader.dll'), {
      force: true
    });
  }
  if (options.externalWeb) {
    const web = path.join(path.dirname(executable), 'web');
    if (await exists(web)) {
      await rm(path.join(outputDirectory, 'web'), { recursive: true, force: true });
      await cp(web, path.join(outputDirectory, 'web'), { recursive: true });
    }
  } else {
    await rm(path.join(outputDirectory, 'web'), {
      recursive: true,
      force: true
    });
  }
  await stageWindowsResources(projectRoot, config, outputDirectory);
  return output;
}

export async function packageWindows(projectRoot, config, options = {}) {
  const executable = await buildWindows(projectRoot, config, options);
  const outputs = [await createWindowsPackage(projectRoot, config, executable, options)];
  const profiles = resolveWindowsInstallerProfiles(
    config.bundle,
    options.installer
  );
  const multiple = profiles.length > 1;
  for (const profile of profiles) {
    const variant = profile.id ?? (multiple ? profile.type : undefined);
    outputs.push(
      await createWindowsInstaller(
        projectRoot,
        config,
        executable,
        profile,
        { ...options, installerVariant: variant }
      )
    );
  }
  return outputs;
}

export function resolveWindowsInstallerProfiles(bundle, requested) {
  let profiles = [];
  if (Array.isArray(bundle?.windowsInstallers)) {
    profiles = bundle.windowsInstallers.map((profile) => ({ ...profile }));
  } else if (bundle?.windowsInstaller) {
    profiles = [
      typeof bundle.windowsInstaller === 'string'
        ? { type: bundle.windowsInstaller }
        : { ...bundle.windowsInstaller }
    ];
  }
  if (!requested) {
    return profiles;
  }
  if (!/^[A-Za-z0-9][A-Za-z0-9._-]{0,63}$/.test(requested)) {
    throw new Error(`Invalid installer: ${requested}`);
  }
  if (profiles.length > 0) {
    const byId = profiles.filter((profile) => profile.id === requested);
    if (byId.length > 0) {
      return byId;
    }
    const byType = profiles.filter((profile) => profile.type === requested);
    if (byType.length > 0) {
      return byType;
    }
    if (['nsis', 'msi', 'inno'].includes(requested)) {
      return [{ type: requested }];
    }
    throw new Error(`Unknown Windows installer profile: ${requested}`);
  }
  if (!['nsis', 'msi', 'inno'].includes(requested)) {
    throw new Error(`Invalid installer: ${requested}`);
  }
  return [{ type: requested }];
}

export async function createWindowsPackage(
  projectRoot,
  config,
  executable,
  options = {}
) {
  const staging = path.join(projectRoot, '.ksm', 'package', 'windows');
  const outputDirectory = packageOutputDirectory(projectRoot);
  const output = path.join(
    outputDirectory,
    `${config.packageName}-${config.version}-windows.zip`
  );
  const sourceDirectory = path.dirname(executable);

  await rm(staging, { recursive: true, force: true });
  await mkdir(staging, { recursive: true });
  await mkdir(outputDirectory, { recursive: true });
  try {
    await copyFile(executable, path.join(staging, path.basename(executable)));
    await stageWindowsResources(projectRoot, config, staging);
    await writeFile(
      path.join(staging, 'README.txt'),
      [
        `${config.packageName} ${config.version}`,
        '',
        'Run the executable on Windows with the Evergreen WebView2 Runtime installed.',
        options.bundleWebview2Loader
          ? 'WebView2Loader.dll is included because the package was built with the loader option.'
          : 'WebView2Loader.dll is not bundled by default.',
        options.externalWeb
          ? 'The web directory must remain beside the executable.'
          : 'Web assets are embedded in the executable.',
        ''
      ].join('\r\n'),
      'utf8'
    );

    if (options.externalWeb) {
      const web = path.join(sourceDirectory, 'web');
      if (!(await exists(web))) {
        throw new Error(
          'External web assets were not produced beside the executable.'
        );
      }
      await cp(web, path.join(staging, 'web'), { recursive: true });
    }
    if (options.bundleWebview2Loader) {
      const loader = path.join(sourceDirectory, 'WebView2Loader.dll');
      if (await exists(loader)) {
        await copyFile(loader, path.join(staging, 'WebView2Loader.dll'));
      }
    }

    await createZipArchive(staging, output);
  } finally {
    await rm(staging, { recursive: true, force: true });
  }
  return output;
}

export async function findCMake() {
  return findCommand('cmake') ?? (await visualStudioEnvironment())?.cmake;
}

export async function createWindowsInstaller(
  projectRoot,
  config,
  executable,
  installerType,
  options = {}
) {
  const profile =
    typeof installerType === 'string'
      ? { type: installerType }
      : { ...installerType };
  if (!['nsis', 'msi', 'inno'].includes(profile.type)) {
    throw new Error(`Unsupported Windows installer type: ${profile.type}`);
  }
  const variant = options.installerVariant
    ? `-${String(options.installerVariant).replace(/[^A-Za-z0-9._-]/g, '-')}`
    : '';
  const style = profile.style ?? {};
  const installerIcon = style.icon
    ? await resolveProjectFile(
        projectRoot,
        style.icon,
        'configuration.bundle.windowsInstaller.style.icon'
      )
    : await resolveProjectIcon(
        projectRoot,
        config.icons?.installer,
        '.ico',
        'configuration.icons.installer'
      );
  const styleAssets = {};
  if (style.headerImage) {
    styleAssets.headerImage = await resolveProjectFile(
      projectRoot,
      style.headerImage,
      'configuration.bundle.windowsInstaller.style.headerImage'
    );
  }
  if (style.sidebarImage) {
    styleAssets.sidebarImage = await resolveProjectFile(
      projectRoot,
      style.sidebarImage,
      'configuration.bundle.windowsInstaller.style.sidebarImage'
    );
  }
  if (style.wizardImage) {
    styleAssets.wizardImage = await resolveProjectFile(
      projectRoot,
      style.wizardImage,
      'configuration.bundle.windowsInstaller.style.wizardImage'
    );
  }
  const licenseFile = profile.licenseFile
    ? await resolveProjectFile(
        projectRoot,
        profile.licenseFile,
        'configuration.bundle.windowsInstaller.licenseFile'
      )
    : undefined;
  const staging = path.join(
    projectRoot,
    '.ksm',
    'package',
    'installer'
  );
  const outputDirectory = packageOutputDirectory(projectRoot);
  await mkdir(staging, { recursive: true });
  await mkdir(outputDirectory, { recursive: true });
  const appName = config.packageName;
  const version = config.version;

  if (profile.type === 'nsis') {
    const makensis = findCommand('makensis');
    if (!makensis) {
      throw new Error(
        'NSIS is not installed. Install NSIS and add makensis to PATH.'
      );
    }
    const output = path.join(
      outputDirectory,
      `${appName}-${version}${variant}-setup.exe`
    );
    const nsi = path.join(staging, `install-${Date.now()}.nsi`);
    let languageCommand = '!insertmacro MUI_LANGUAGE "SimpChinese"';
    if (style.font) {
      const languageDirectory = await prepareNsisLanguage(
        staging,
        makensis,
        style.font
      );
      languageCommand = `!insertmacro MUI_LANGUAGEEX "${languageDirectory}" "SimpChinese"`;
    }
    await writeFile(
      nsi,
      '\ufeff' + createNsisInstallerScript({
        config,
        executable,
        output,
        installerIcon,
        profile,
        style,
        styleAssets,
        licenseFile,
        languageCommand
      }),
      'utf8'
    );
    await run(makensis, [nsi], { cwd: projectRoot });
    await rm(nsi, { force: true });
    return output;
  }

  if (profile.type === 'msi') {
    const candle = findCommand('candle');
    const light = findCommand('light');
    if (!candle || !light) {
      throw new Error(
        'MSI packaging requires the WiX Toolset (candle and light).'
      );
    }
    const upgradeCode = stableWindowsUpgradeCode(appName);
    const output = path.join(
      outputDirectory,
      `${appName}-${version}${variant}-setup.msi`
    );
    const wxs = path.join(staging, `install-${Date.now()}.wxs`);
    const wixobj = path.join(staging, `install-${Date.now()}.wixobj`);
    await writeFile(wxs, createWindowsMsiSource(
      config,
      executable,
      installerIcon,
      upgradeCode,
      profile
    ), 'utf8');
    const extension = profile.allowChangeInstallDir === true || profile.desktopShortcut === true || profile.startMenuShortcut === true
      ? ['-ext', 'WixUIExtension']
      : [];
    await run(candle, [wxs, ...extension, '-o', wixobj], { cwd: projectRoot });
    await run(light, [wixobj, ...extension, '-out', output], { cwd: projectRoot });
    await rm(wxs, { force: true });
    await rm(wixobj, { force: true });
    return output;
  }

  if (profile.type === 'inno') {
    const iscc = findCommand('iscc');
    if (!iscc) {
      throw new Error(
        'Inno Setup packaging requires ISCC (iscc) in PATH.'
      );
    }
    const outputBase = `${appName}-${version}${variant}-setup`;
    const output = path.join(outputDirectory, `${outputBase}.exe`);
    const script = path.join(staging, `install-${Date.now()}.iss`);
    const chineseMessages = path.join(
      path.dirname(iscc),
      'Languages',
      'ChineseSimplified.isl'
    );
    const languageMessagesFile = (await exists(chineseMessages))
      ? 'compiler:Languages\\ChineseSimplified.isl'
      : 'compiler:Default.isl';
    await writeFile(
      script,
      '\ufeff' + createInnoSetupScript({
        config,
        executable,
        outputDirectory,
        outputBaseName: outputBase,
        installerIcon,
        profile,
        style,
        styleAssets,
        licenseFile,
        languageMessagesFile
      }),
      'utf8'
    );
    await run(iscc, ['/Qp', script], { cwd: projectRoot });
    await rm(script, { force: true });
    return output;
  }

  throw new Error(`Unsupported Windows installer type: ${profile.type}`);
}

async function resolveProjectFile(projectRoot, relativePath, label) {
  const root = path.resolve(projectRoot);
  const absolute = path.resolve(root, relativePath);
  const inside = (base, candidate) => {
    const relative = path.relative(base, candidate);
    return (
      relative === '' ||
      (!relative.startsWith(`..${path.sep}`) &&
        relative !== '..' &&
        !path.isAbsolute(relative))
    );
  };
  if (!inside(root, absolute)) {
    throw new Error(`${label} must stay inside the project.`);
  }
  if (!(await exists(absolute))) {
    throw new Error(`${label} does not exist: ${relativePath}`);
  }
  const resolvedRoot = await realpath(root);
  const resolved = await realpath(absolute);
  if (!inside(resolvedRoot, resolved)) {
    throw new Error(`${label} must stay inside the project.`);
  }
  return resolved;
}

async function prepareNsisLanguage(staging, makensis, font) {
  const executableDirectory = path.dirname(makensis);
  const candidates = [
    executableDirectory,
    path.join(executableDirectory, '..'),
    path.join(executableDirectory, '..', '..')
  ];
  let languageRoot;
  for (const candidate of candidates) {
    const root = path.resolve(candidate);
    if (
      await exists(
        path.join(root, 'Contrib', 'Language files', 'SimpChinese.nlf')
      )
    ) {
      languageRoot = root;
      break;
    }
  }
  if (!languageRoot) {
    throw new Error(
      'NSIS language files were not found next to makensis; cannot apply style.font.'
    );
  }
  const sourceDirectory = path.join(
    languageRoot,
    'Contrib',
    'Language files'
  );
  const targetDirectory = path.join(staging, 'language');
  await mkdir(targetDirectory, { recursive: true });
  const raw = await readFile(
    path.join(sourceDirectory, 'SimpChinese.nlf'),
    'utf8'
  );
  const bom = raw.charCodeAt(0) === 0xfeff ? '\ufeff' : '';
  const lines = raw.replace(/^\ufeff/, '').split(/\r?\n/);
  const commentIndex = lines.findIndex((line) =>
    line.startsWith('# Font and size')
  );
  if (commentIndex === -1 || commentIndex + 1 >= lines.length) {
    throw new Error('NSIS SimpChinese.nlf has no font entry to override.');
  }
  lines[commentIndex + 1] = font;
  await writeFile(
    path.join(targetDirectory, 'SimpChinese.nlf'),
    bom + lines.join('\r\n'),
    'utf8'
  );
  await copyFile(
    path.join(sourceDirectory, 'SimpChinese.nsh'),
    path.join(targetDirectory, 'SimpChinese.nsh')
  );
  return targetDirectory;
}

export function createNsisInstallerScript({
  config,
  executable,
  output,
  installerIcon,
  profile = {},
  style = {},
  styleAssets = {},
  licenseFile,
  languageCommand = '!insertmacro MUI_LANGUAGE "SimpChinese"'
}) {
  const appName = config.packageName;
  const version = config.version;
  const appExe = path.basename(executable);
  const perMachine = profile.perMachine !== false;
  const allowChangeInstallDir = profile.allowChangeInstallDir !== false;
  const desktopShortcut = profile.desktopShortcut !== false;
  const startMenuShortcut = profile.startMenuShortcut !== false;
  const runAfterInstall = profile.runAfterInstall !== false;
  const theme = style.theme ?? 'modern';
  const installDir =
    profile.installDir ??
    (perMachine
      ? `$PROGRAMFILES64\\Kasumi\\${appName}`
      : `$LOCALAPPDATA\\Programs\\Kasumi\\${appName}`);
  const uninstallKey = `${perMachine ? 'HKLM' : 'HKCU'} "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\${appName}"`;
  const lines = [
    '!include "MUI2.nsh"',
    'Unicode true',
    `Name ${JSON.stringify(appName)}`,
    `BrandingText ${JSON.stringify(style.brandText ?? appName)}`,
    `OutFile ${JSON.stringify(output)}`,
    `InstallDir "${installDir}"`,
    `RequestExecutionLevel ${perMachine ? 'admin' : 'user'}`,
    '!define MUI_ABORTWARNING'
  ];
  if (style.backgroundColor) {
    const bg = style.backgroundColor.slice(1).toUpperCase();
    lines.push(`!define MUI_BGCOLOR "${bg}"`);
    if (style.foregroundColor) {
      const fg = style.foregroundColor.slice(1).toUpperCase();
      lines.push(`!define MUI_INSTFILESPAGE_COLORS "${fg} ${bg}"`);
    }
  }
  if (style.foregroundColor) {
    lines.push(
      `!define MUI_TEXTCOLOR "${style.foregroundColor.slice(1).toUpperCase()}"`
    );
  }
  if (theme !== 'minimal') {
    lines.push('!define MUI_FINISHPAGE_RUN_TEXT "运行 ' + appName + '"');
    if (runAfterInstall) {
      lines.push(`!define MUI_FINISHPAGE_RUN "$INSTDIR\\${appExe}"`);
    }
  }
  if (theme === 'modern' || theme === 'compact') {
    if (style.title) {
      lines.push(`!define MUI_WELCOMEPAGE_TITLE ${JSON.stringify(style.title)}`);
    }
    if (style.welcomeText) {
      lines.push(`!define MUI_WELCOMEPAGE_TEXT ${JSON.stringify(style.welcomeText)}`);
    }
  }
  if (installerIcon) {
    lines.push(`!define MUI_ICON ${JSON.stringify(installerIcon)}`);
    lines.push(`!define MUI_UNICON ${JSON.stringify(installerIcon)}`);
  }
  if (styleAssets.headerImage) {
    lines.push('!define MUI_HEADERIMAGE');
    lines.push(
      `!define MUI_HEADERIMAGE_BITMAP ${JSON.stringify(styleAssets.headerImage)}`
    );
  }
  if (styleAssets.sidebarImage) {
    lines.push(
      `!define MUI_WELCOMEFINISHPAGE_BITMAP ${JSON.stringify(styleAssets.sidebarImage)}`
    );
  }
  if (theme === 'modern') {
    lines.push('!insertmacro MUI_PAGE_WELCOME');
  }
  if (licenseFile) {
    lines.push(`!insertmacro MUI_PAGE_LICENSE ${JSON.stringify(licenseFile)}`);
  }
  if (allowChangeInstallDir) {
    lines.push('!insertmacro MUI_PAGE_DIRECTORY');
  }
  lines.push('!insertmacro MUI_PAGE_INSTFILES');
  if (theme !== 'minimal') {
    lines.push('!insertmacro MUI_PAGE_FINISH');
  }
  lines.push('!insertmacro MUI_UNPAGE_CONFIRM');
  lines.push('!insertmacro MUI_UNPAGE_INSTFILES');
  lines.push(languageCommand);
  lines.push('');
  lines.push('Section "Main"');
  lines.push('  SetOutPath "$INSTDIR"');
  lines.push(`  File ${JSON.stringify(executable)}`);
  lines.push('  WriteUninstaller "$INSTDIR\\Uninstall.exe"');
  if (desktopShortcut) {
    lines.push(
      `  CreateShortcut "$DESKTOP\\${appName}.lnk" "$INSTDIR\\${appExe}"`
    );
  }
  if (startMenuShortcut) {
    lines.push(`  CreateDirectory "$SMPROGRAMS\\${appName}"`);
    lines.push(
      `  CreateShortcut "$SMPROGRAMS\\${appName}\\${appName}.lnk" "$INSTDIR\\${appExe}"`
    );
    lines.push(
      `  CreateShortcut "$SMPROGRAMS\\${appName}\\卸载 ${appName}.lnk" "$INSTDIR\\Uninstall.exe"`
    );
  }
  lines.push(`  WriteRegStr ${uninstallKey} "DisplayName" "${appName}"`);
  lines.push(`  WriteRegStr ${uninstallKey} "DisplayVersion" "${version}"`);
  lines.push(`  WriteRegStr ${uninstallKey} "Publisher" "Kasumi"`);
  lines.push(`  WriteRegStr ${uninstallKey} "DisplayIcon" "$INSTDIR\\${appExe}"`);
  lines.push(`  WriteRegStr ${uninstallKey} "InstallLocation" "$INSTDIR"`);
  lines.push(`  WriteRegStr ${uninstallKey} "UninstallString" "$\\"$INSTDIR\\Uninstall.exe$\\""`);
  lines.push(`  WriteRegDWORD ${uninstallKey} "NoModify" 1`);
  lines.push(`  WriteRegDWORD ${uninstallKey} "NoRepair" 1`);
  lines.push('SectionEnd');
  lines.push('');
  lines.push('Section "Uninstall"');
  lines.push('  RMDir /r "$INSTDIR"');
  if (desktopShortcut) {
    lines.push(`  Delete "$DESKTOP\\${appName}.lnk"`);
  }
  if (startMenuShortcut) {
    lines.push(`  RMDir /r "$SMPROGRAMS\\${appName}"`);
  }
  lines.push(`  DeleteRegKey ${uninstallKey}`);
  lines.push('SectionEnd');
  lines.push('');
  return lines.join('\r\n');
}

export function stableWindowsInnoAppId(packageName) {
  const hex = createHash('sha256')
    .update(`kasumi-windows-inno:${packageName}`)
    .digest('hex')
    .slice(0, 32);
  const variant = ((Number.parseInt(hex[16], 16) & 0x3) | 0x8).toString(16);
  return [
    hex.slice(0, 8),
    hex.slice(8, 12),
    `5${hex.slice(13, 16)}`,
    `${variant}${hex.slice(17, 20)}`,
    hex.slice(20, 32)
  ].join('-').toUpperCase();
}

function normalizeInnoDir(value) {
  return value
    .replace(/^\$PROGRAMFILES64\\?/i, '{autopf}\\')
    .replace(/^\$LOCALAPPDATA\\?/i, '{localappdata}\\')
    .replace(/^\{autopf\}$/i, '{autopf}');
}

export function createInnoSetupScript({
  config,
  executable,
  outputDirectory,
  outputBaseName,
  installerIcon,
  profile = {},
  style = {},
  styleAssets = {},
  licenseFile,
  languageMessagesFile = 'compiler:Languages\\ChineseSimplified.isl'
}) {
  const appName = config.packageName;
  const displayName = style.brandText ?? appName;
  const version = config.version;
  const perMachine = profile.perMachine !== false;
  const allowChangeInstallDir = profile.allowChangeInstallDir !== false;
  const desktopShortcut = profile.desktopShortcut !== false;
  const startMenuShortcut = profile.startMenuShortcut !== false;
  const runAfterInstall = profile.runAfterInstall !== false;
  const theme = style.theme ?? 'modern';
  const appearance = style.appearance ?? 'light';
  const defaultDir = profile.installDir
    ? normalizeInnoDir(profile.installDir)
    : perMachine
      ? `{autopf}\\Kasumi\\${appName}`
      : `{localappdata}\\Programs\\Kasumi\\${appName}`;
  const lines = [
    '[Setup]',
    `AppId=${stableWindowsInnoAppId(appName)}`,
    `AppName=${displayName}`,
    `AppVersion=${version}`,
    'AppPublisher=Kasumi',
    `DefaultDirName=${defaultDir}`,
    `DisableDirPage=${allowChangeInstallDir ? 'no' : 'yes'}`,
    `PrivilegesRequired=${perMachine ? 'admin' : 'lowest'}`,
    'ArchitecturesAllowed=x64compatible',
    'ArchitecturesInstallIn64BitMode=x64compatible',
    `OutputDir=${outputDirectory}`,
    `OutputBaseFilename=${outputBaseName}`,
    `UninstallDisplayName=${displayName}`,
    'Compression=lzma2/ultra64',
    'SolidCompression=yes',
    `WizardStyle=modern ${appearance}${appearance === 'dark' ? ' includetitlebar' : ''}`,
    `DisableWelcomePage=${theme === 'modern' ? 'no' : 'yes'}`,
    'WizardResizable=yes',
    `DisableFinishedPage=${theme === 'minimal' ? 'yes' : 'no'}`
  ];
  if (installerIcon) {
    lines.push(`SetupIconFile=${installerIcon}`);
  }
  if (licenseFile) {
    lines.push(`LicenseFile=${licenseFile}`);
  }
  if (styleAssets.wizardImage) {
    lines.push(`WizardImageFile=${styleAssets.wizardImage}`);
  } else if (styleAssets.sidebarImage) {
    lines.push(`WizardImageFile=${styleAssets.sidebarImage}`);
  }
  if (styleAssets.headerImage) {
    lines.push(`WizardSmallImageFile=${styleAssets.headerImage}`);
    lines.push('WizardSmallImageBackColor=clNone');
  }
  if (styleAssets.wizardImage || styleAssets.sidebarImage) {
    lines.push('WizardImageStretch=yes');
  }
  lines.push('', '[Languages]');
  lines.push(
    languageMessagesFile === 'compiler:Languages\\ChineseSimplified.isl'
      ? 'Name: "chinesesimplified"; MessagesFile: "compiler:Languages\\ChineseSimplified.isl"'
      : 'Name: "english"; MessagesFile: "compiler:Default.isl"'
  );
  lines.push('', '[Tasks]');
  if (desktopShortcut) {
    lines.push('Name: "desktopicon"; Description: "创建桌面快捷方式"; Flags: unchecked');
  }
  if (startMenuShortcut) {
    lines.push('Name: "startmenuicon"; Description: "创建开始菜单快捷方式"; Flags: checkedonce');
  }
  lines.push('', '[Files]');
  lines.push(`Source: "${executable}"; DestDir: "{app}"; Flags: ignoreversion`);
  lines.push('', '[Icons]');
  if (desktopShortcut) {
    lines.push(`Name: "{autodesktop}\\${displayName}"; Filename: "{app}\\${path.basename(executable)}"; Tasks: desktopicon`);
  }
  if (startMenuShortcut) {
    lines.push(`Name: "{group}\\${displayName}"; Filename: "{app}\\${path.basename(executable)}"; Tasks: startmenuicon`);
    lines.push(`Name: "{group}\\卸载 ${displayName}"; Filename: "{uninstallexe}"; Tasks: startmenuicon`);
  }
  if (runAfterInstall) {
    lines.push('', '[Run]');
    lines.push(`Filename: "{app}\\${path.basename(executable)}"; Description: "运行 ${displayName}"; Flags: nowait postinstall skipifsilent`);
  }
  lines.push('');
  return lines.join('\r\n');
}

export function stableWindowsUpgradeCode(packageName) {
  const hex = createHash('sha256')
    .update(`kasumi-windows-msi:${packageName}`)
    .digest('hex')
    .slice(0, 32);
  const variant = ((Number.parseInt(hex[16], 16) & 0x3) | 0x8).toString(16);
  return [
    hex.slice(0, 8),
    hex.slice(8, 12),
    `5${hex.slice(13, 16)}`,
    `${variant}${hex.slice(17, 20)}`,
    hex.slice(20, 32)
  ].join('-').toUpperCase();
}

export function createWindowsMsiSource(
  config,
  executable,
  installerIcon,
  upgradeCode = stableWindowsUpgradeCode(config.packageName),
  profile = {}
) {
  const appNameRaw = config.packageName;
  const appName = xmlEscape(appNameRaw);
  const perMachine = profile.perMachine !== false;
  const scope = perMachine ? 'perMachine' : 'perUser';
  const allowChangeInstallDir = profile.allowChangeInstallDir === true;
  const desktopShortcut = profile.desktopShortcut === true;
  const startMenuShortcut = profile.startMenuShortcut === true;
  const directoryLines = buildMsiDirectories(
    appNameRaw,
    profile.installDir,
    perMachine
  );
  const componentLines = [
    '      <Component Id="MainExecutable" Guid="*" Win64="yes">',
    `        <File Id="MainExe" Source="${xmlEscape(executable)}" KeyPath="yes" />`
  ];
  if (desktopShortcut) {
    componentLines.push(
      `        <Shortcut Id="DesktopShortcut" Directory="DesktopFolder" Name="${appName}" WorkingDirectory="APPLICATIONFOLDER" Advertise="no" />`
    );
  }
  if (startMenuShortcut) {
    componentLines.push(
      `        <Shortcut Id="StartMenuShortcut" Directory="ApplicationProgramsFolder" Name="${appName}" WorkingDirectory="APPLICATIONFOLDER" Advertise="no" />`
    );
  }
  componentLines.push('      </Component>');
  if (startMenuShortcut) {
    componentLines.push('      <Component Id="ApplicationShortcuts" Guid="*" Win64="yes">');
    componentLines.push('        <RemoveFolder Id="RemoveProgramsFolder" Directory="ApplicationProgramsFolder" On="uninstall" />');
    componentLines.push(`        <RegistryValue Root="${perMachine ? 'HKLM' : 'HKCU'}" Key="Software\\${appNameRaw}" Name="Installed" Type="integer" Value="1" KeyPath="yes" />`);
    componentLines.push('      </Component>');
  }
  const directories = ['    <Directory Id="TARGETDIR" Name="SourceDir">'];
  if (desktopShortcut) {
    directories.push('      <Directory Id="DesktopFolder" Name="Desktop" />');
  }
  directories.push(...directoryLines);
  if (startMenuShortcut) {
    directories.push('      <Directory Id="ProgramMenuFolder">');
    directories.push(`        <Directory Id="ApplicationProgramsFolder" Name="${appName}" />`);
    directories.push('      </Directory>');
  }
  directories.push('    </Directory>');
  return [
    '<?xml version="1.0" encoding="UTF-8"?>',
    '<Wix xmlns="http://schemas.microsoft.com/wix/2006/wi">',
    `  <Product Id="*" Name="${appName}" Language="1033"`,
    `           Version="${xmlEscape(config.version)}" Manufacturer="Kasumi"`,
    `           UpgradeCode="${upgradeCode}">`,
    `    <Package InstallerVersion="500" Compressed="yes" InstallScope="${scope}" Platform="x64" />`,
    '    <Media Id="1" Cabinet="product.cab" EmbedCab="yes" />',
    `    <MajorUpgrade DowngradeErrorMessage="A newer version of ${appName} is already installed." />`,
    '    <Property Id="ARPNOMODIFY" Value="1" />',
    ...(installerIcon
      ? [
          '    <Icon Id="ProductIcon" SourceFile="' +
            xmlEscape(installerIcon) +
            '" />',
          '    <Property Id="ARPPRODUCTICON" Value="ProductIcon" />'
        ]
      : []),
    ...(allowChangeInstallDir
      ? [
          '    <Property Id="WIXUI_INSTALLDIR" Value="APPLICATIONFOLDER" />',
          '    <UIRef Id="WixUI_InstallDir" />'
        ]
      : []),
    ...directories,
    '    <ComponentGroup Id="ProductComponents" Directory="APPLICATIONFOLDER">',
    ...componentLines,
    '    </ComponentGroup>',
    '    <Feature Id="MainFeature" Title="Main Feature" Level="1">',
    '      <ComponentGroupRef Id="ProductComponents" />',
    '    </Feature>',
    '  </Product>',
    '</Wix>',
    ''
  ].join('\r\n');
}

function buildMsiDirectories(appName, installDir, perMachine) {
  const defaultRoot = perMachine ? 'ProgramFiles64Folder' : 'LocalAppDataFolder';
  if (!installDir) {
    return [
      `      <Directory Id="${defaultRoot}" Name="${perMachine ? 'PFiles' : 'LocalAppData'}">`,
      '        <Directory Id="INSTALLFOLDER" Name="Kasumi">',
      `          <Directory Id="APPLICATIONFOLDER" Name="${xmlEscape(appName)}" />`,
      '        </Directory>',
      '      </Directory>'
    ];
  }
  if (installDir.includes('..')) {
    throw new Error('installDir must not contain parent directory segments.');
  }
  let root = defaultRoot;
  let rootName = perMachine ? 'PFiles' : 'LocalAppData';
  let value = installDir.replace(/\//g, '\\').replace(/^["']|["']$/g, '');
  let underTarget = false;
  const prefixes = [
    [/^\$PROGRAMFILES64\\?/i, 'ProgramFiles64Folder', 'PFiles'],
    [/^\[ProgramFiles64Folder\]\\?/i, 'ProgramFiles64Folder', 'PFiles'],
    [/^\{autopf\}\\?/i, 'ProgramFiles64Folder', 'PFiles'],
    [/^\$LOCALAPPDATA\\?/i, 'LocalAppDataFolder', 'LocalAppData'],
    [/^\[LocalAppDataFolder\]\\?/i, 'LocalAppDataFolder', 'LocalAppData'],
    [/^\{localappdata\}\\?/i, 'LocalAppDataFolder', 'LocalAppData']
  ];
  for (const [pattern, id, name] of prefixes) {
    if (pattern.test(value)) {
      root = id;
      rootName = name;
      value = value.replace(pattern, '');
      break;
    }
  }
  if (/^[A-Za-z]:\\?/.test(value)) {
    underTarget = true;
    value = value.replace(/^[A-Za-z]:\\?/, '');
  }
  const segments = value.split('\\').map((part) => part.trim()).filter(Boolean);
  if (segments.length === 0) {
    segments.push(appName);
  }
  const lines = [];
  const indent = '      ';
  if (underTarget) {
    let prefix = indent;
    segments.forEach((segment, index) => {
      const isLast = index === segments.length - 1;
      const id = isLast ? 'APPLICATIONFOLDER' : `INSTALLSEG${index}`;
      lines.push(`${prefix}<Directory Id="${id}" Name="${xmlEscape(segment)}">`);
      prefix += '  ';
    });
    for (let index = segments.length - 1; index >= 0; index -= 1) {
      lines.push(`${' '.repeat(6 + index * 2)}</Directory>`);
    }
    return lines;
  }
  lines.push(`${indent}<Directory Id="${root}" Name="${rootName}">`);
  let prefix = `${indent}  `;
  segments.forEach((segment, index) => {
    const isLast = index === segments.length - 1;
    const id = isLast ? 'APPLICATIONFOLDER' : `INSTALLSEG${index}`;
    lines.push(`${prefix}<Directory Id="${id}" Name="${xmlEscape(segment)}">`);
    prefix += '  ';
  });
  for (let index = segments.length - 1; index >= 0; index -= 1) {
    lines.push(`${indent}${'  '.repeat(index + 1)}</Directory>`);
  }
  lines.push(`${indent}</Directory>`);
  return lines;
}

export async function findVcpkgToolchain(visualStudio) {
  if (process.env.CMAKE_TOOLCHAIN_FILE) {
    return process.env.CMAKE_TOOLCHAIN_FILE;
  }
  if (process.env.VCPKG_ROOT) {
    return path.join(
      process.env.VCPKG_ROOT,
      'scripts',
      'buildsystems',
      'vcpkg.cmake'
    );
  }
  const environment =
    visualStudio ?? (await visualStudioEnvironment());
  return environment?.vcpkgToolchain;
}

export function resolveCacheDirectory(env = process.env) {
  const configured = env.KASUMI_CACHE_DIR?.trim();
  if (configured) {
    return path.resolve(configured);
  }
  if (process.platform === 'win32') {
    const base = env.LOCALAPPDATA || env.APPDATA;
    if (base) {
      return path.join(base, 'Kasumi', 'Cache');
    }
  } else if (process.platform === 'darwin') {
    return path.join(env.HOME || homedir(), 'Library', 'Caches', 'Kasumi');
  }
  const xdg = env.XDG_CACHE_HOME;
  return path.join(
    xdg || path.join(env.HOME || homedir(), '.cache'),
    'kasumi'
  );
}

export async function discoverLegacyVcpkgCaches(projectRoot, options = {}) {
  if (options.discoverLegacy === false) {
    return { downloads: [], archives: [] };
  }
  const downloads = new Set();
  const archives = new Set();
  const addProjectCache = async (directory) => {
    const cacheRoot = path.join(path.resolve(directory), '.ksm', 'vcpkg');
    const downloadsDirectory = path.join(cacheRoot, 'downloads');
    if (await exists(downloadsDirectory)) {
      downloads.add(downloadsDirectory);
    }
    const archivesDirectory = path.join(cacheRoot, 'archives');
    if (await exists(archivesDirectory)) {
      archives.add(archivesDirectory);
    }
  };
  const addDownloadsDirectory = async (directory) => {
    if (!directory) {
      return;
    }
    const resolved = path.resolve(directory);
    if (await exists(resolved)) {
      downloads.add(resolved);
    }
  };

  await addProjectCache(projectRoot);

  const configuredSeeds = process.env.KASUMI_VCPKG_SEED_DIRS ?? '';
  for (const entry of configuredSeeds.split(';').map((value) => value.trim())) {
    if (!entry) {
      continue;
    }
    const resolved = path.resolve(entry);
    if (await exists(path.join(resolved, '.ksm', 'vcpkg', 'downloads'))) {
      await addProjectCache(resolved);
    } else {
      await addDownloadsDirectory(resolved);
    }
  }

  if (process.env.VCPKG_DOWNLOADS) {
    await addDownloadsDirectory(process.env.VCPKG_DOWNLOADS);
  }
  if (process.env.VCPKG_ROOT) {
    await addDownloadsDirectory(
      path.join(process.env.VCPKG_ROOT, 'downloads')
    );
  }
  if (options.vcpkgToolchain) {
    const vcpkgRoot = path.resolve(
      path.dirname(options.vcpkgToolchain),
      '..',
      '..'
    );
    await addDownloadsDirectory(path.join(vcpkgRoot, 'downloads'));
  }

  if (options.discoverSiblings !== false) {
    const parent = path.dirname(path.resolve(projectRoot));
    const currentProject = path.resolve(projectRoot);
    const skipNames = new Set([
      '.git',
      '.ksm',
      'android',
      'build',
      'dist',
      'frontend',
      'node_modules',
      'vendor',
      'windows'
    ]);
    let entries = [];
    try {
      entries = await readdir(parent, { withFileTypes: true });
    } catch {
      entries = [];
    }
    let scanned = 0;
    const considerProject = async (directory) => {
      const resolved = path.resolve(directory);
      if (resolved === currentProject) {
        return false;
      }
      if (!(await exists(path.join(resolved, 'kasumi.config.json')))) {
        return false;
      }
      const before = downloads.size + archives.size;
      await addProjectCache(resolved);
      return downloads.size + archives.size > before;
    };
    for (const entry of entries) {
      if (scanned >= 64 || downloads.size >= 12) {
        break;
      }
      if (
        !entry.isDirectory() ||
        entry.name.startsWith('.') ||
        skipNames.has(entry.name)
      ) {
        continue;
      }
      scanned += 1;
      await considerProject(path.join(parent, entry.name));
    }

  }

  return {
    downloads: [...downloads],
    archives: [...archives]
  };
}

async function mergeCacheTree(source, destination) {
  let copied = 0;
  let entries;
  try {
    entries = await readdir(source, { withFileTypes: true });
  } catch {
    return 0;
  }
  for (const entry of entries) {
    if (
      entry.name.endsWith('.part') ||
      entry.name.endsWith('.tmp') ||
      entry.name.endsWith('.lock')
    ) {
      continue;
    }
    const sourcePath = path.join(source, entry.name);
    const destinationPath = path.join(destination, entry.name);
    if (entry.isDirectory()) {
      await mkdir(destinationPath, { recursive: true });
      copied += await mergeCacheTree(sourcePath, destinationPath);
      continue;
    }
    if (!entry.isFile() || (await exists(destinationPath))) {
      continue;
    }
    let created = false;
    try {
      await mkdir(path.dirname(destinationPath), { recursive: true });
      await link(sourcePath, destinationPath);
      created = true;
    } catch {
      try {
        await copyFile(
          sourcePath,
          destinationPath,
          constants.COPYFILE_EXCL
        );
        created = true;
      } catch {
        created = false;
      }
    }
    if (created) {
      copied += 1;
    }
  }
  return copied;
}

async function seedArchiveCache(targetDirectory, sourceDirectories) {
  let copied = 0;
  for (const source of sourceDirectories) {
    if (path.resolve(source) === path.resolve(targetDirectory)) {
      continue;
    }
    copied += await mergeCacheTree(source, targetDirectory);
  }
  if (copied > 0) {
    console.log(`[ksm] reused ${copied} vcpkg binary cache file(s)`);
  }
  return copied;
}

export async function createVcpkgEnvironment(projectRoot, options = {}) {
  const installed = path.join(projectRoot, '.ksm', 'vcpkg', 'installed');
  const cacheRoot = options.cacheDirectory
    ? path.resolve(options.cacheDirectory)
    : resolveCacheDirectory();
  const sharedRoot = path.join(cacheRoot, 'vcpkg');
  let downloads = path.join(sharedRoot, 'downloads');
  let archives = path.join(sharedRoot, 'archives');
  let registries = path.join(sharedRoot, 'registries');
  let usingSharedCache = true;
  try {
    await Promise.all([
      mkdir(downloads, { recursive: true }),
      mkdir(archives, { recursive: true }),
      mkdir(registries, { recursive: true })
    ]);
  } catch (error) {
    usingSharedCache = false;
    const fallbackRoot = path.join(projectRoot, '.ksm', 'vcpkg');
    downloads = path.join(fallbackRoot, 'downloads');
    archives = path.join(fallbackRoot, 'archives');
    registries = path.join(fallbackRoot, 'registries');
    await Promise.all([
      mkdir(downloads, { recursive: true }),
      mkdir(archives, { recursive: true }),
      mkdir(registries, { recursive: true })
    ]);
    console.warn(
      `[ksm] shared vcpkg cache is unavailable (${formatCacheError(error)}); ` +
        `using project cache: ${fallbackRoot}`
    );
  }
  await mkdir(installed, { recursive: true });

  const legacy = await discoverLegacyVcpkgCaches(projectRoot, options);
  let seedDirectories = [];
  if (usingSharedCache) {
    console.log(`[ksm] vcpkg shared cache: ${sharedRoot}`);
    seedDirectories = legacy.downloads.filter(
      (directory) => path.resolve(directory) !== path.resolve(downloads)
    );
    if (seedDirectories.length > 0) {
      console.log(
        `[ksm] vcpkg cache reuse enabled from ${seedDirectories.length} existing location(s)`
      );
    }
    await seedArchiveCache(archives, legacy.archives);
  }

  return {
    ...process.env,
    X_VCPKG_REGISTRIES_CACHE: registries,
    VCPKG_DEFAULT_BINARY_CACHE: archives,
    VCPKG_BINARY_SOURCES: `clear;files,${archives},readwrite`,
    VCPKG_DOWNLOADS: downloads,
    X_VCPKG_ASSET_SOURCES: buildVcpkgAssetSources(seedDirectories),
    KASUMI_VCPKG_SEED_DIRS: seedDirectories.join(';'),
    installed
  };
}

function formatCacheError(error) {
  return error instanceof Error ? error.message : String(error);
}

export function buildVcpkgAssetSources(seedDirectories = []) {
  const script = path.resolve(
    path.dirname(fileURLToPath(import.meta.url)),
    '..',
    'bin',
    'vcpkg-download.mjs'
  );
  const seeds = [...new Set(seedDirectories)]
    .filter(Boolean)
    .map((directory) => `--seed-dir ${shellQuote(directory)}`)
    .join(' ');
  return [
    'clear',
    `x-script,${shellQuote(process.execPath)} ${shellQuote(script)}` +
      (seeds ? ` ${seeds}` : '') +
      ' {url} {sha512} {dst}'
  ].join(';');
}

function shellQuote(value) {
  return `"${String(value).replaceAll('"', '\\"')}"`;
}

function cmakePath(value) {
  return value ? value.replaceAll('\\', '/') : '';
}

function xmlEscape(value) {
  return String(value)
    .replaceAll('&', '&amp;')
    .replaceAll('"', '&quot;')
    .replaceAll('<', '&lt;')
    .replaceAll('>', '&gt;');
}

async function visualStudioEnvironment() {
  if (process.platform !== 'win32') {
    return undefined;
  }
  const vswhere = path.join(
    process.env['ProgramFiles(x86)'] ?? 'C:\\Program Files (x86)',
    'Microsoft Visual Studio',
    'Installer',
    'vswhere.exe'
  );
  if (!(await exists(vswhere))) {
    return undefined;
  }
  const result = spawnSync(
    vswhere,
    [
      '-latest',
      '-products',
      '*',
      '-requires',
      'Microsoft.VisualStudio.Component.VC.Tools.x86.x64',
      '-property',
      'installationPath'
    ],
    { encoding: 'utf8' }
  );
  const installation = result.stdout?.trim();
  if (result.status !== 0 || !installation) {
    return undefined;
  }
  const vcvars = path.join(
    installation,
    'VC',
    'Auxiliary',
    'Build',
    'vcvars64.bat'
  );
  const ninja =
    path.join(
      installation,
      'Common7',
      'IDE',
      'CommonExtensions',
      'Microsoft',
      'CMake',
      'Ninja',
      'ninja.exe'
    );
  const cmake = path.join(
    installation,
    'Common7',
    'IDE',
    'CommonExtensions',
    'Microsoft',
    'CMake',
    'CMake',
    'bin',
    'cmake.exe'
  );
  const vcpkgToolchain = path.join(
    installation,
    'VC',
    'vcpkg',
    'scripts',
    'buildsystems',
    'vcpkg.cmake'
  );
  if (
    !(await exists(vcvars)) ||
    !(await exists(ninja)) ||
    !(await exists(cmake))
  ) {
    return undefined;
  }
  return {
    vcvars,
    ninja,
    cmake,
    vcpkgToolchain: await exists(vcpkgToolchain)
      ? vcpkgToolchain
      : undefined
  };
}

async function hasCMakeCache(buildDirectory) {
  return exists(path.join(buildDirectory, 'CMakeCache.txt'));
}

async function resetManifestModeMismatch(buildDirectory, manifestMode) {
  const cache = await readText(path.join(buildDirectory, 'CMakeCache.txt'));
  if (!cache) {
    return;
  }
  const match = cache.match(
    /^Z_VCPKG_CHECK_MANIFEST_MODE:INTERNAL=(ON|OFF)$/m
  );
  if (!match || (match[1] === 'ON') === manifestMode) {
    return;
  }
  await rm(buildDirectory, { recursive: true, force: true });
}

async function runCMake(command, args, cwd, visualStudio, env) {
  const environment = { ...env, VSLANG: '1033' };
  if (!visualStudio) {
    await run(command, args, { cwd, env: environment });
    return;
  }
  const buildEnvironment = await visualStudioBuildEnvironment(
    visualStudio.vcvars,
    environment,
    cwd
  );
  await run(
    command,
    args,
    { cwd, env: buildEnvironment }
  );
}

const visualStudioEnvironments = new Map();

async function visualStudioBuildEnvironment(vcvars, baseEnvironment, projectRoot) {
  const cacheKey = `${vcvars}\0${baseEnvironment.PATH ?? ''}`;
  const cached = visualStudioEnvironments.get(cacheKey);
  if (cached) {
    return cached;
  }
  const cacheDirectory = path.join(
    projectRoot,
    '.ksm',
    'cache'
  );
  await mkdir(cacheDirectory, { recursive: true });
  const script = path.join(
    cacheDirectory,
    `vcvars-${process.pid}-${Date.now()}.cmd`
  );
  await writeFile(
    script,
    '@echo off\r\ncall "%KASUMI_VCVARS%" >nul || exit /b 1\r\nset\r\n',
    'utf8'
  );
  try {
    const result = spawnSync(
      process.env.ComSpec ?? 'cmd.exe',
      ['/d', '/c', script],
      {
        env: { ...baseEnvironment, KASUMI_VCVARS: vcvars },
        encoding: 'utf8',
        windowsHide: true
      }
    );
    if (result.status !== 0) {
      throw new Error('The Visual Studio build environment could not be loaded.');
    }
    const environment = { ...baseEnvironment };
    for (const line of result.stdout.split(/\r?\n/)) {
      const separator = line.indexOf('=');
      if (separator <= 0) {
        continue;
      }
      const key = line.slice(0, separator);
      environment[key] = line.slice(separator + 1);
    }
    visualStudioEnvironments.set(cacheKey, environment);
    return environment;
  } finally {
    await rm(script, { force: true });
  }
}

export async function runWindowsDevelopment(
  projectRoot,
  config,
  server,
  options = {}
) {
  const host = await startWindowsDevelopment(
    projectRoot,
    config,
    server,
    options
  );
  await host.waitForExit();
}

export async function startWindowsDevelopment(
  projectRoot,
  config,
  server,
  options = {}
) {
  const buildDirectory = windowsBuildDirectory(projectRoot, {
    devMode: true
  });
  const executable =
    options.executable ?? await findWindowsExecutable(buildDirectory);
  const webviewData = path.join(projectRoot, '.ksm', 'dev', 'webview2');
  await mkdir(webviewData, { recursive: true });
  const child = spawnLongRunning(
    executable,
    [
      '--url',
      server.url,
      '--dev',
      '--user-data-folder',
      webviewData
    ],
    {
      cwd: path.dirname(executable),
      env: options.env
    }
  );
  const exit = new Promise((resolve) => {
    child.once('exit', (code, signal) => resolve({ code, signal }));
  });
  await waitForProcessSpawn(child);
  options.onSpawn?.(child);
  return {
    child,
    executable,
    waitForExit() {
      return exit;
    },
    async stop(timeoutMs = 5000) {
      if (child.exitCode !== null || child.signalCode !== null) {
        return;
      }
      terminateProcessTree(child.pid);
      await waitForProcessExit(child, timeoutMs).catch(() => undefined);
    }
  };
}

async function configureWindows(
  projectRoot,
  cmake,
  args,
  buildDirectory,
  visualStudio,
  environment
) {
  const canReuse =
    await cmakeCacheMatches(buildDirectory, args) &&
    await cmakeConfigurationComplete(buildDirectory) &&
    await exists(path.join(environment.installed, 'vcpkg', 'status'));
  if (!canReuse) {
    await runCMake(
      cmake,
      args,
      projectRoot,
      visualStudio,
      environment
    );
  }
}

async function cmakeConfigurationComplete(buildDirectory) {
  const cache = await readText(path.join(buildDirectory, 'CMakeCache.txt'));
  if (!cache) {
    return false;
  }
  if (/^CMAKE_GENERATOR:INTERNAL=Ninja$/m.test(cache)) {
    return exists(path.join(buildDirectory, 'build.ninja'));
  }
  return true;
}

export async function cmakeCacheMatches(buildDirectory, args) {
  const cache = await readText(path.join(buildDirectory, 'CMakeCache.txt'));
  if (!cache) {
    return false;
  }
  const expected = args
    .filter((argument) => argument.startsWith('-D'))
    .map((argument) => argument.slice(2).split(/=(.*)/s))
    .filter(([key, value]) => key && value !== undefined);
  if (expected.length === 0) {
    return true;
  }
  const cached = new Map();
  for (const line of cache.split(/\r?\n/)) {
    const separator = line.indexOf(':');
    const equals = line.indexOf('=', separator + 1);
    if (separator === -1 || equals === -1) {
      continue;
    }
    cached.set(line.slice(0, separator), line.slice(equals + 1));
  }
  return expected.every(
    ([key, value]) =>
      normalizeCMakeValue(cached.get(key)) === normalizeCMakeValue(value)
  );
}

function normalizeCMakeValue(value) {
  return String(value ?? '')
    .replaceAll('\\', '/')
    .replace(/\/+$/, '')
    .toLowerCase();
}

async function readText(file) {
  try {
    return (await readFile(file, 'utf8')).trim();
  } catch {
    return undefined;
  }
}

export async function supportsWindowsDevMode(projectRoot) {
  const cmake = await readText(
    path.join(projectRoot, 'windows', 'CMakeLists.txt')
  );
  return cmake?.includes('KASUMI_DEV_MODE') === true;
}

function windowsBuildDirectory(projectRoot, options) {
  if (options.devMode) {
    return path.join(projectRoot, '.ksm', 'dev', 'windows');
  }
  return path.join(
    projectRoot,
    '.ksm',
    'build',
    options.bundleWebview2Loader ? 'windows-loader' : 'windows'
  );
}

async function findWindowsExecutable(buildDirectory) {
  const candidates = [
    path.join(buildDirectory, 'Release', 'kasumi_app.exe'),
    path.join(buildDirectory, 'kasumi_app.exe')
  ];
  for (const candidate of candidates) {
    if (await exists(candidate)) {
      return candidate;
    }
  }
  throw new Error('Windows application executable was not produced.');
}
