import assert from 'node:assert/strict';
import test from 'node:test';
import {
  createInnoSetupScript,
  createNsisInstallerScript,
  createWindowsMsiSource,
  resolveWindowsInstallerProfiles,
  stableWindowsInnoAppId,
  stableWindowsUpgradeCode
} from '../src/windows.mjs';

const config = {
  packageName: 'music-storm',
  version: '26.11.15'
};

test('generates a valid, stable Windows MSI upgrade code', () => {
  const first = stableWindowsUpgradeCode('music-storm');
  const second = stableWindowsUpgradeCode('music-storm');
  const other = stableWindowsUpgradeCode('other-app');

  assert.match(
    first,
    /^[0-9A-F]{8}-[0-9A-F]{4}-5[0-9A-F]{3}-[89AB][0-9A-F]{3}-[0-9A-F]{12}$/
  );
  assert.equal(first, second);
  assert.notEqual(first, other);
  assert.notEqual(first, '00000000-0000-0000-0000-000000000000');
});

test('generates WiX source with media, per-machine install and major upgrade', () => {
  const xml = createWindowsMsiSource(
    config,
    'C:\\build\\music-storm.exe',
    'C:\\app\\icons\\installer.ico'
  );

  assert.match(xml, /<Media Id="1" Cabinet="product\.cab" EmbedCab="yes" \/>/);
  assert.match(xml, /InstallScope="perMachine"/);
  assert.match(xml, /<MajorUpgrade DowngradeErrorMessage="[^"]+" \/>/);
  assert.match(xml, /<Component Id="MainExecutable" Guid="\*" Win64="yes">/);
  assert.match(xml, /<File Id="MainExe" Source="C:\\build\\music-storm\.exe" KeyPath="yes" \/>/);
  assert.match(xml, /UpgradeCode="[0-9A-F-]{36}"/);
});

test('escapes XML-sensitive installer metadata', () => {
  const xml = createWindowsMsiSource(
    {
      packageName: 'music&storm',
      version: '26.11.15'
    },
    'C:\\build\\a&b.exe',
    undefined
  );

  assert.match(xml, /Name="music&amp;storm"/);
  assert.match(xml, /Source="C:\\build\\a&amp;b\.exe"/);
});



const WINDOWS_SEP = String.fromCharCode(92);
function winPath(...parts) {
  return parts.join(WINDOWS_SEP);
}

test('resolves multiple installer profiles and CLI overrides', () => {
  const profiles = resolveWindowsInstallerProfiles({
    windowsInstallers: [
      { id: 'slim', type: 'nsis', style: { theme: 'minimal' } },
      { id: 'full', type: 'nsis', style: { theme: 'modern' } },
      { type: 'inno' }
    ]
  });
  assert.equal(profiles.length, 3);
  assert.deepEqual(
    resolveWindowsInstallerProfiles(
      { windowsInstallers: profiles },
      'slim'
    ).map((profile) => profile.id),
    ['slim']
  );
  assert.equal(
    resolveWindowsInstallerProfiles(
      { windowsInstallers: profiles },
      'nsis'
    ).length,
    2
  );
  assert.deepEqual(
    resolveWindowsInstallerProfiles({ windowsInstaller: 'nsis' }, 'msi'),
    [{ type: 'msi' }]
  );
  assert.throws(
    () => resolveWindowsInstallerProfiles({ windowsInstaller: 'nsis' }, 'missing'),
    /Unknown Windows installer profile|Invalid installer/
  );
});

test('generates a customizable NSIS installer with directory page and shortcuts', () => {
  const exe = winPath('C:', 'build', 'music-storm.exe');
  const out = winPath('C:', 'out', 'music-storm-26.12.17-setup.exe');
  const icon = winPath('C:', 'app', 'icons', 'installer.ico');
  const header = winPath('C:', 'app', 'assets', 'header.bmp');
  const sidebar = winPath('C:', 'app', 'assets', 'side.bmp');
  const license = winPath('C:', 'app', 'assets', 'license.txt');
  const script = createNsisInstallerScript({
    config: { packageName: 'music-storm', version: '26.12.17' },
    executable: exe,
    output: out,
    installerIcon: icon,
    profile: {
      installDir: '$PROGRAMFILES64' + WINDOWS_SEP + 'MusicStorm',
      allowChangeInstallDir: true,
      perMachine: true,
      desktopShortcut: true,
      startMenuShortcut: true,
      runAfterInstall: true
    },
    style: {
      theme: 'modern',
      title: '安装 Music Storm',
      brandText: 'MusicStorm Installer',
      welcomeText: '欢迎安装 Music Storm。',
      backgroundColor: '#09090B',
      foregroundColor: '#FAFAFA'
    },
    styleAssets: { headerImage: header, sidebarImage: sidebar },
    licenseFile: license
  });
  assert.match(script, /!include "MUI2\.nsh"/);
  assert.ok(script.includes('InstallDir "$PROGRAMFILES64' + WINDOWS_SEP + 'MusicStorm"'));
  assert.match(script, /RequestExecutionLevel admin/);
  assert.match(script, /!insertmacro MUI_PAGE_WELCOME/);
  assert.ok(script.includes('MUI_PAGE_LICENSE ' + JSON.stringify(license)));
  assert.match(script, /!insertmacro MUI_PAGE_DIRECTORY/);
  assert.match(script, /!insertmacro MUI_PAGE_FINISH/);
  assert.ok(script.includes('MUI_HEADERIMAGE_BITMAP ' + JSON.stringify(header)));
  assert.ok(script.includes('MUI_WELCOMEFINISHPAGE_BITMAP ' + JSON.stringify(sidebar)));
  assert.match(script, /!define MUI_WELCOMEPAGE_TITLE "安装 Music Storm"/);
  assert.match(script, /!define MUI_BGCOLOR "09090B"/);
  assert.match(script, /!define MUI_TEXTCOLOR "FAFAFA"/);
  assert.match(script, /!define MUI_INSTFILESPAGE_COLORS "FAFAFA 09090B"/);
  assert.ok(script.includes('CreateShortcut "$DESKTOP' + WINDOWS_SEP + 'music-storm.lnk"'));
  assert.ok(script.includes('CreateShortcut "$SMPROGRAMS' + WINDOWS_SEP + 'music-storm' + WINDOWS_SEP + 'music-storm.lnk"'));
  assert.ok(script.includes('WriteRegStr HKLM "Software' + WINDOWS_SEP + 'Microsoft' + WINDOWS_SEP + 'Windows' + WINDOWS_SEP + 'CurrentVersion' + WINDOWS_SEP + 'Uninstall' + WINDOWS_SEP + 'music-storm" "DisplayVersion" "26.12.17"'));
  assert.ok(script.includes('!define MUI_FINISHPAGE_RUN "$INSTDIR' + WINDOWS_SEP + 'music-storm.exe"'));
});

test('supports per-user NSIS installs and disabling directory selection', () => {
  const script = createNsisInstallerScript({
    config: { packageName: 'sample-app', version: '1.0.0' },
    executable: winPath('C:', 'build', 'sample-app.exe'),
    output: winPath('C:', 'out', 'sample-app-1.0.0-setup.exe'),
    profile: {
      allowChangeInstallDir: false,
      perMachine: false,
      desktopShortcut: false,
      startMenuShortcut: false,
      runAfterInstall: false
    },
    style: { theme: 'minimal' }
  });
  assert.match(script, /RequestExecutionLevel user/);
  assert.ok(script.includes('InstallDir "$LOCALAPPDATA' + WINDOWS_SEP + 'Programs' + WINDOWS_SEP + 'Kasumi' + WINDOWS_SEP + 'sample-app"'));
  assert.doesNotMatch(script, /MUI_PAGE_DIRECTORY/);
  assert.doesNotMatch(script, /MUI_PAGE_WELCOME/);
  assert.doesNotMatch(script, /MUI_PAGE_FINISH/);
  assert.doesNotMatch(script, /CreateShortcut/);
  assert.match(script, /WriteRegStr HKCU /);
});

test('generates Inno Setup script with custom style and optional install dir', () => {
  const exe = winPath('C:', 'build', 'music-storm.exe');
  const outDir = winPath('C:', 'out');
  const icon = winPath('C:', 'app', 'icons', 'installer.ico');
  const wizardImage = winPath('C:', 'app', 'assets', 'wizard.bmp');
  const headerImage = winPath('C:', 'app', 'assets', 'small.bmp');
  const license = winPath('C:', 'app', 'assets', 'license.txt');
  const script = createInnoSetupScript({
    config: { packageName: 'music-storm', version: '26.12.17' },
    executable: exe,
    outputDirectory: outDir,
    outputBaseName: 'music-storm-26.12.17-setup',
    installerIcon: icon,
    profile: {
      installDir: '$PROGRAMFILES64' + WINDOWS_SEP + 'MusicStorm',
      allowChangeInstallDir: true,
      perMachine: true,
      desktopShortcut: false,
      startMenuShortcut: true,
      runAfterInstall: true
    },
    style: {
      theme: 'modern',
      appearance: 'dark',
      title: 'Music Storm Setup',
      brandText: 'Music Storm'
    },
    styleAssets: { wizardImage, headerImage },
    licenseFile: license
  });
  assert.ok(script.includes(`AppId=${stableWindowsInnoAppId('music-storm')}`));
  assert.ok(script.includes('DefaultDirName={autopf}' + WINDOWS_SEP + 'MusicStorm'));
  assert.match(script, /DisableDirPage=no/);
  assert.match(script, /PrivilegesRequired=admin/);
  assert.match(script, /WizardStyle=modern dark includetitlebar/);
  assert.match(script, /WizardResizable=yes/);
  assert.match(script, /AppName=Music Storm/);
  assert.match(script, /DisableWelcomePage=no/);
  assert.ok(script.includes('SetupIconFile=' + icon));
  assert.ok(script.includes('WizardImageFile=' + wizardImage));
  assert.ok(script.includes('WizardSmallImageFile=' + headerImage));
  assert.ok(script.includes('LicenseFile=' + license));
  assert.ok(script.includes('Source: "' + exe + '"; DestDir: "{app}"'));
  assert.doesNotMatch(script, /desktopicon/);
  assert.ok(script.includes('Filename: "{app}' + WINDOWS_SEP + 'music-storm.exe"'));
});

test('per-user Inno install omits directory page and uses lowest privileges', () => {
  const script = createInnoSetupScript({
    config: { packageName: 'sample-app', version: '1.0.0' },
    executable: winPath('C:', 'build', 'sample-app.exe'),
    outputDirectory: winPath('C:', 'out'),
    outputBaseName: 'sample-app-1.0.0-setup',
    profile: {
      allowChangeInstallDir: false,
      perMachine: false,
      runAfterInstall: false
    },
    style: { theme: 'minimal' }
  });
  assert.ok(script.includes('DefaultDirName={localappdata}' + WINDOWS_SEP + 'Programs' + WINDOWS_SEP + 'Kasumi' + WINDOWS_SEP + 'sample-app'));
  assert.match(script, /DisableDirPage=yes/);
  assert.match(script, /PrivilegesRequired=lowest/);
  assert.match(script, /DisableFinishedPage=yes/);
  assert.doesNotMatch(script, /\[Run\]/);
});

test('MSI profile supports per-user, custom directory, UI and shortcuts', () => {
  const xml = createWindowsMsiSource(
    config,
    winPath('C:', 'build', 'music-storm.exe'),
    undefined,
    stableWindowsUpgradeCode(config.packageName),
    {
      allowChangeInstallDir: true,
      perMachine: false,
      installDir: '$LOCALAPPDATA' + WINDOWS_SEP + 'Programs' + WINDOWS_SEP + 'MusicStorm',
      desktopShortcut: true,
      startMenuShortcut: true
    }
  );
  assert.match(xml, /InstallScope="perUser"/);
  assert.match(xml, /<Directory Id="LocalAppDataFolder" Name="LocalAppData">/);
  assert.match(xml, /<Directory Id="INSTALLSEG0" Name="Programs">/);
  assert.match(xml, /<Directory Id="APPLICATIONFOLDER" Name="MusicStorm">/);
  assert.match(xml, /<Property Id="WIXUI_INSTALLDIR" Value="APPLICATIONFOLDER" \/>/);
  assert.match(xml, /<UIRef Id="WixUI_InstallDir" \/>/);
  assert.match(xml, /<Shortcut Id="DesktopShortcut" Directory="DesktopFolder"/);
  assert.match(xml, /<Shortcut Id="StartMenuShortcut" Directory="ApplicationProgramsFolder"/);
  assert.doesNotMatch(xml, /<ComponentRef Id="ApplicationShortcuts" \/>/);
  assert.match(xml, /<Component Id="ApplicationShortcuts" Guid="\*" Win64="yes">/);
});
