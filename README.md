<table width="100%" align="center">
    <tr>
        <td>
            <img src="images/kasumi-logo-1.png" />
        </td>
    </tr>
</table>

<div align="center">
    <h2>KirakiraDokidoki</h2>
    一套 Web 前端构建更原生、轻量、快速的应用程序
</div>

Kasumi 提供统一的 TypeScript API、命令协议、权限校验、原生宿主和项目脚手架。前端可使用
Vite、React、Vue、Next.js 或 Nuxt，Windows 使用 Win32 + WebView2，Android 使用
WebView 与原生宿主服务。

Kasumi 按渐进式插件框架演进：核心只保留协议、宿主生命周期、权限边界与事件基础设施，
内置能力和常用能力都由框架插件承载。新增原生能力必须先定义协议与插件清单，再补齐双端
插件、前端 API、插件包和测试；常用组合方法封装在插件前端 API 中复用现有原子命令，同时从
`kasumi-bridge` 子路径、对应插件包与 `KSM` 根入口导出。

## 快速开始

需要 Node.js 20 或更高版本，以及 pnpm 11。

### 创建应用

```bash
pnpm create kasumi
pnpm create kasumi my-app --all
pnpm create kasumi my-app --template vue
pnpm create kasumi my-app --template nextjs
```

交互式运行会先询问应用目录或名称，再显示 `basic`、`react`、`vue`、`nextjs`、
`nuxtjs`、`basic-workspace`、`react-workspace`、`vue-workspace` 模板菜单。传入
`--template <name>` 可跳过选择；`--yes` 使用默认应用名和 `basic` 模板。

初始化器会生成前后端分离的项目、下载对应的 Windows SDK 与 Android Maven 仓库，并安装
`kasumi-bridge`、`kasumi-cli` 和前端依赖。

```bash
cd my-app
pnpm ksm doctor
pnpm ksm dev
pnpm ksm build
```

`ksm build` 默认构建 Windows。显式构建 Android 或双端：

```bash
pnpm ksm build --android
pnpm ksm build --all
```

### 从源码开发框架

```bash
pnpm install
pnpm typecheck
pnpm test:contract
pnpm ksm doctor
pnpm ksm build --all
```

## 配置

根目录 `kasumi.config.json` 只保留应用开发需要的字段：

```json
{
  "$schema": "./protocol/kasumi.config.schema.json",
  "icons": {
    "window": "icons/icon.ico",
    "tray": "icons/icon.ico",
    "installer": "icons/icon.ico",
    "android": "icons/android.png"
  },
  "windows": {
    "packageName": "my-app",
    "version": "0.1.0",
    "commands": "all",
    "decorations": true,
    "window": {
      "width": 1280,
      "height": 800,
      "minWidth": 960,
      "minHeight": 600,
      "maxWidth": 1920,
      "maxHeight": 1200
    },
    "errorPage": {
      "backgroundColor": "#0B0B0D",
      "cardColor": "#15171D",
      "borderColor": "#2B2F38",
      "textColor": "#F5F6FA",
      "mutedTextColor": "#9CA3AF",
      "accentColor": "#8B5CF6",
      "errorColor": "#FF6B6B",
      "title": "应用启动失败",
      "hint": "请检查网络、WebView2 Runtime 或应用配置后重试"
    }
  },
  "android": {
    "packageName": "dev.kasumi.my_app",
    "version": "0.1.0",
    "commands": "all"
  }
}
```

框架自身的发布版本只维护在 `version.json`。修改后运行 `pnpm version:sync` 同步 npm
包、根应用配置、vcpkg manifest 和 Python 包元数据；Windows CMake 与 Android Gradle
在构建时读取该文件并生成运行时版本常量。

`commands` 支持两种写法：

| 写法 | 行为 |
| --- | --- |
| `"all"` | 加载该平台协议矩阵中的全部命令，宿主仍会按平台过滤 |
| `["ping", "capabilities.query", "..."]` | 只启用显式列出的命令，必须包含两个核心命令 |

显式 allowlist 中出现重复命令、未知命令、跨平台命令或缺少 `ping`、
`capabilities.query` 时，配置校验会直接失败。`"all"` 会在配置加载阶段展开为当前平台的
完整命令列表，运行时行为与显式数组一致。

`windows.decorations` 控制 Windows 原生标题栏，默认值为 `true`。设置为 `false` 后，
系统标题栏会隐藏，但窗口边框、拖动边缘、最小尺寸和工作区约束仍然保留，原生
`WS_CAPTION` / `WS_THICKFRAME` 样式也保留给 DWM，因此最小化、最大化、还原和关闭的
系统动画仍然生效。Kasumi 不会
自动生成最小化、最大化和关闭按钮，页面需要自行提供这些控件并调用
`KSM.window.minimize()`、`KSM.window.maximize()` 和 `KSM.window.close()`。
同样的设置也可写在 `windows.window.decorations`，顶层 `windows.decorations` 优先。
`windows.window` 的 `width` / `height` 设置初始窗口尺寸，`minWidth` / `minHeight`
设置可拖动的最小尺寸，`maxWidth` / `maxHeight` 设置最大尺寸；`0` 最大尺寸表示不限制，
尺寸单位为 DIP。

`windows.errorPage` 自定义 WebView2 初始化失败或导航失败面板的颜色、标题与提示。颜色接受
`#RRGGBB` 或 `#AARRGGBB`，省略时按窗口背景自动选择浅色或深色配色。初始化加载态仍使用
窗口背景对应的默认表面；失败面板会显示错误原因、URL 和日志路径，并隐藏底层 WebView2
原生错误页。

`windows.crash` 控制 Windows 原生崩溃处理，默认开启：未处理异常、未捕获的 C++ 异常与
`abort()` 会追加写入 `%LOCALAPPDATA%\Kasumi\Logs\<executable-name>.log`，并弹出原生
崩溃对话框显示异常代码、异常位置与日志路径。`enabled` 控制是否安装处理器，`dialog`
控制是否弹出对话框，`stackTrace` 控制日志是否包含寄存器、调用栈与已加载模块（默认
`true`；设为 `false` 时只保留异常摘要）。调用栈依赖 `dbghelp`，PDB 与 EXE 同目录时可解析
符号与行号，否则输出模块名与偏移。直接使用 CMake 时对应 `KASUMI_CRASH_ENABLED`、
`KASUMI_CRASH_DIALOG`、`KASUMI_CRASH_STACK_TRACE`。

`windows.cRPC` 启用 Windows cRPC 模式：前端通过 `KSM.crpc.request`（命令 `crpc.request`）把请求交给 C++ 后端，由后端用 WinHTTP 统一发送并处理 AES-256-GCM 加密。配置包含 `enabled`、`baseUrl`（HTTPS 基址）与 `key`（base64 编码的 32 字节密钥）；启用时需要在 `windows.permissions` 中加入 `crpc.request`。请求会以 POST 发送到 `baseUrl + path`，请求与响应体均为 `{"v":1,"iv":"<base64 12B>","data":"<base64 ciphertext+tag>"}` 信封，明文 JSON 为 `{"v":1,"method":"GET|POST","path":"...","headers":[...],"body":...}`；响应信封解密后返回 `{ status, headers, data }`，未启用时命令返回 `NOT_SUPPORTED`。

`icons` 使用项目内相对路径。`window`、`tray`、`installer` 必须是 `.ico`，`android`
必须是方形 `.png`。`window` 同时写入 EXE 版本资源、窗口标题栏和任务栏；`tray` 用于
托盘图标，未配置时回退到 `window`；`installer` 用于 NSIS/MSI/Inno 安装包；`android` 会
复制为 Android 启动器图标。路径越界、扩展名不匹配或文件缺失时构建会直接失败。

Windows 安装器通过根级 `bundle.windowsInstaller` 或 `bundle.windowsInstallers` 配置，支持
NSIS、MSI 与 Inno Setup 多种方案，并可为每个方案设置安装目录、是否允许用户修改安装位置、
全机/当前用户安装、快捷方式、许可文件以及 `style.theme` 等视觉主题。

自定义标题栏需要声明可拖拽区域，并把交互控件排除在拖拽区域之外：

```css
.titlebar {
  -webkit-app-region: drag;
  app-region: drag;
}

.titlebar button,
.titlebar input {
  -webkit-app-region: no-drag;
  app-region: no-drag;
}
```

Android 没有 `decorations` 字段，平台校验会拒绝该字段。

## 前端调用

```ts
import { KSM } from "kasumi-bridge";

KSM.init();

const [pong, capabilities, appInfo] = await Promise.all([
  KSM.ping(),
  KSM.get(),
  KSM.app.getInfo(),
]);

console.log(pong.pong, capabilities.commands, appInfo.version);
```

## 插件与 SQL

内置插件清单位于 `protocol/plugins.json`。`core` 由路由层实现，其余模块全部注册为原生
插件。Windows 默认提供 `fs`、`dialog`、`clipboard`、`notification`、`window`、`http`、
`shell`、`sql`、`path`、`store`、`os` 和 `log`；Android 额外提供 `device`。也可以向
`KSMWebView2Host` 或
`KSMWebViewHost` 注册自定义 `KSMPlugin`。自定义插件命令会进入 `capabilities.query`，
但不会跳过参数、权限和来源校验。

插件元数据同时记录 npm 前端入口、平台矩阵、默认权限和命令所有权。`codegen` 会生成
`KSM_PLUGIN_METADATA`，Windows 和 Android 也会得到同一份清单。文件系统、对话框和 SQL
均可使用独立前端包，调用方式与 Tauri 2 的插件包一致：

```bash
pnpm add kasumi-bridge kasumi-plugin-fs kasumi-plugin-dialog kasumi-plugin-sql
pnpm add kasumi-plugin-clipboard kasumi-plugin-notification kasumi-plugin-window
pnpm add kasumi-plugin-http kasumi-plugin-shell kasumi-plugin-device
pnpm add kasumi-plugin-path kasumi-plugin-store kasumi-plugin-os kasumi-plugin-log
```

```ts
import { readText } from "kasumi-plugin-fs";
import { confirm } from "kasumi-plugin-dialog";

const text = await readText({ path: "app://data/notes.txt" });
const answer = await confirm({
  title: "继续",
  message: `读取 ${text.length} 个字符？`,
});
```

`KSM.fs`、`KSM.dialog`、`KSM.sql`、`KSM.path`、`KSM.store`、`KSM.os` 和 `KSM.log`
等根入口继续作为兼容 API。所有非 `core` 插件都由
Windows / Android 原生插件注册表派发；除 `core` 外的生成插件 ID 都允许同 ID 自定义
插件替换，但替换实现必须完整声明该插件的全部生成命令。

```ts
const drivers = await KSM.sql.drivers();
const connection = await KSM.sql.open({
  driver: "sqlite",
  url: "app://data/app.db",
});

const rows = await KSM.sql.query({
  connectionId: connection.connectionId,
  statement: "SELECT name FROM sqlite_master",
});

await KSM.sql.close({ connectionId: connection.connectionId });
```

SQLite 在两端内置。Windows 还会自动发现系统 MySQL / MariaDB 和 PostgreSQL ODBC
驱动，只有检测成功的驱动才会出现在 `sql.drivers`。MongoDB 和 Android 远程数据库通过
`KSMSqlDriver` SPI 注册宿主驱动；前端应先查询可用驱动，不能假设远程数据库客户端
已经随应用打包。

`path`、`store`、`os` 和 `log` 是与数据库同级的独立插件。路径操作只处理虚拟根，
存储使用 `app://data/.kasumi/store.json`，系统信息不采集持久设备标识，日志写入平台
调试通道且不会自动持久化：

```ts
const roots = await KSM.path.dirs();
const notePath = await KSM.path.join({
  base: roots.data,
  segments: ["notes", "entry.txt"],
});

await KSM.store.set({
  key: "profile",
  value: { theme: "light" },
});
const profile = await KSM.store.get({ key: "profile" });

const system = await KSM.os.getInfo();
await KSM.log.write({
  level: "info",
  message: `opened ${notePath.path} on ${system.platform}`,
});
```

页面只通过宿主提供的消息通道通信。来源校验、命令 allowlist、权限、虚拟文件路径和平台限制
仍由 Windows 或 Android 宿主执行。生产模式只接受 `https://app.local`；开发 origin
仅在 Windows `dev` 或 Android debug APK 中启用。Android WebView 的非应用导航会被直接
拦截，外部链接必须通过 `KSM.shell.openExternal()` 打开，并由宿主配置精确 origin 白名单。

## 常用命令

| 命令 | 作用 |
| --- | --- |
| `pnpm ksm dev` | 启动 Windows 开发宿主与前端开发服务器 |
| `pnpm ksm dev --android` | 通过 `adb reverse` 在 Android 上开发 |
| `pnpm ksm build` | 默认构建 Windows |
| `pnpm ksm build --windows` | 构建 Windows EXE |
| `pnpm ksm build --android` | 构建 Android APK |
| `pnpm ksm build --all` | 构建 Windows 与 Android |
| `pnpm ksm package --windows` | 生成 Windows 发布 ZIP |
| `pnpm ksm package --android` | 生成签名 Android release APK |
| `pnpm ksm package --all` | 同时生成两端发布包 |
| `pnpm release:prepare` | 构建并汇总当前版本的全部 Release 附件 |
| `pnpm ksm test` | 运行契约、配置和平台测试 |
| `pnpm ksm doctor` | 检查 SDK、工具链、设备与配置 |
| `pnpm version:show` | 输出 `version.json` 中的框架版本 |
| `pnpm version:sync` | 同步必须保留字面量的派生版本文件 |
| `pnpm version:check` | 检查版本元数据与派生文件是否一致 |
| `pnpm validate:protocol` | 校验协议事实源 |
| `pnpm codegen` | 生成三端契约 |
| `pnpm test:packages` | 测试 CLI、初始化器、桥接和全部插件包 |
| `pnpm test:tarballs` | 安装真实 npm tarball 并构建全部模板 |
| `pnpm pack:packages` | 生成 CLI、初始化器、桥接和全部插件 npm tarball |

Windows 开发模式会监听 `kasumi.config.json`、`windows/` 和 `extensions/`。保存后端
源码或配置后，CLI 自动重建并重启开发宿主；前端页面由开发服务器继续热更新。

## 平台要求

| 平台 | 依赖 |
| --- | --- |
| Windows | Visual Studio C++ 工具链、CMake、vcpkg、Evergreen WebView2 Runtime |
| Android | JDK 21、Android SDK；项目自带 Gradle 8.14.3 Wrapper |

Windows 默认调用系统 Evergreen WebView2，不随应用生成 `WebView2Loader.dll` 或
`.WebView2` 数据目录。需要显式分发 Loader 时使用：

```bash
pnpm ksm build --windows --with-webview2-loader
```

## 构建产物

```text
.ksm/dist/windows/<windows.packageName>.exe
.ksm/dist/android/<android.packageName>-<android.version>.apk
.ksm/dist/packages/<windows.packageName>-<version>-windows.zip
.ksm/dist/packages/<android.packageName>-<version>-android.apk
.ksm/release/kasumi/<version>/kasumi-release.json
.ksm/release/kasumi/<version>/kasumi-windows-sdk-<version>.zip
.ksm/release/kasumi/<version>/kasumi-android-sdk-<version>.aar
.ksm/release/kasumi/<version>/kasumi-android-maven-<version>.zip
.ksm/release/app/<version>/kasumi_win32_example.exe
.ksm/release/app/<version>/kasumi-win32-example-<version>.zip
.ksm/release/app/<version>/kasumi-android-example-<version>.apk
```

Windows 默认将 `frontend/dist/` 嵌入 EXE。Android 将同一份前端产物打包进 APK 的
`assets/`。两种模式都不依赖运行时外部 Web 目录。

`.ksm/dist/` 用于用户项目自身的应用产物。框架维护者在 `.ksm/release/kasumi/<version>/`
汇总 SDK 和 manifest，在 `.ksm/release/app/<version>/` 汇总示例应用产物。执行
`pnpm release:prepare`
会在一次构建结束后统一生成两侧目录，避免手动从多个构建目录收集文件。
`pnpm ksm build --all --target example` 会把示例可执行文件和 APK 直接写入
`.ksm/release/app/<version>/`；`pnpm release:prepare` 再补充可分发的示例 ZIP。

## 发布包

| npm 包 | 作用 |
| --- | --- |
| `create-kasumi` | `pnpm create kasumi` 的项目初始化入口 |
| `kasumi-cli` | 用户项目的 `ksm dev/build/package/test/doctor` |
| `kasumi-bridge` | 前端 `KSM` API、事件总线与生成契约 |
| `kasumi-plugin-fs` | 文件系统插件前端入口 |
| `kasumi-plugin-dialog` | 对话框插件前端入口 |
| `kasumi-plugin-clipboard` | 剪贴板插件前端入口 |
| `kasumi-plugin-notification` | 通知插件前端入口 |
| `kasumi-plugin-window` | 窗口插件前端入口 |
| `kasumi-plugin-http` | HTTPS 下载插件前端入口 |
| `kasumi-plugin-shell` | 外部链接插件前端入口 |
| `kasumi-plugin-device` | Android 设备信息插件前端入口 |
| `kasumi-plugin-sql` | SQL 插件前端入口 |
| `kasumi-plugin-path` | 虚拟路径插件前端入口 |
| `kasumi-plugin-store` | JSON 键值存储插件前端入口 |
| `kasumi-plugin-os` | 系统信息插件前端入口 |
| `kasumi-plugin-log` | 平台日志插件前端入口 |

Windows 发布 ZIP 默认包含 EXE、内嵌 Web 资源和运行说明；显式传入
`--external-web` 时附带 `web/`，传入 `--with-webview2-loader` 时附带
`WebView2Loader.dll`。

Android release 打包前必须提供以下环境变量：

```text
KASUMI_ANDROID_KEYSTORE
KASUMI_ANDROID_KEYSTORE_PASSWORD
KASUMI_ANDROID_KEY_ALIAS
KASUMI_ANDROID_KEY_PASSWORD
```

缺少任一项时 `ksm package --android` 会在构建前失败。APK 生成后会执行
`apksigner verify`，未通过校验的产物不会复制到 `.ksm/dist/packages/`。

GitHub Release 从 `.ksm/release/kasumi/<version>/` 上传框架附件，并从
`.ksm/release/app/<version>/` 上传示例附件。Windows SDK ZIP、Android Maven ZIP 和
`kasumi-release.json` 是初始化器的必需资产。
初始化器会校验 manifest 中的版本、文件大小和 SHA-256。
标签发布流程先完成 GitHub Release 资产，再发布 `kasumi-bridge`、全部
`kasumi-plugin-*`、`kasumi-cli` 和 `create-kasumi`。Windows Authenticode 证书是可选配置：
同时提供 `WINDOWS_CERTIFICATE_BASE64` 和 `WINDOWS_CERTIFICATE_PASSWORD` 时签名示例
ZIP，未配置时发布未签名产物。`NPM_TOKEN` 未配置时 npm 发布任务会跳过，维护者可在
GitHub Release 校验完成后手动发布同一提交的 npm 包。

## 排查

1. 运行 `pnpm ksm doctor` 检查配置、SDK、CMake、Gradle、adb 和 WebView2。
2. Windows 缺少依赖时设置 `VCPKG_ROOT`，CLI 会使用项目内的 `windows/vcpkg.json`。
3. Android 无法解析 Kasumi SDK 时，确认 `vendor/android/repo/` 包含 `dev/kasumi/kasumi/`。
4. 页面空白时先确认 `frontend/dist/` 已生成，再检查宿主资源加载日志。
5. 命令返回 `NOT_SUPPORTED` 时，检查 `kasumi.config.json` 的 allowlist 和平台矩阵。
6. 初始化器无法下载 SDK 时，检查 GitHub Release 标签、资产文件名和 manifest。

## 许可证

Kasumi 使用 MIT License，版权署名为 `YuiNijika`。

## 文档与协议

- 开发文档：<https://blog.miomoe.cn/docs/kasumi/development>
- 协议说明：[`protocol/README.md`](protocol/README.md)
- 初始化器：[`packages/create-kasumi/README.md`](packages/create-kasumi/README.md)
- 构建 CLI：[`packages/kasumi-cli/README.md`](packages/kasumi-cli/README.md)
- 前端桥接：[`packages/kasumi-bridge/README.md`](packages/kasumi-bridge/README.md)
- 文件系统插件：[`packages/kasumi-plugin-fs/README.md`](packages/kasumi-plugin-fs/README.md)
- 对话框插件：[`packages/kasumi-plugin-dialog/README.md`](packages/kasumi-plugin-dialog/README.md)
- 剪贴板插件：[`packages/kasumi-plugin-clipboard/README.md`](packages/kasumi-plugin-clipboard/README.md)
- 通知插件：[`packages/kasumi-plugin-notification/README.md`](packages/kasumi-plugin-notification/README.md)
- 窗口插件：[`packages/kasumi-plugin-window/README.md`](packages/kasumi-plugin-window/README.md)
- HTTP 插件：[`packages/kasumi-plugin-http/README.md`](packages/kasumi-plugin-http/README.md)
- Shell 插件：[`packages/kasumi-plugin-shell/README.md`](packages/kasumi-plugin-shell/README.md)
- Device 插件：[`packages/kasumi-plugin-device/README.md`](packages/kasumi-plugin-device/README.md)
- SQL 插件：[`packages/kasumi-plugin-sql/README.md`](packages/kasumi-plugin-sql/README.md)
- Path 插件：[`packages/kasumi-plugin-path/README.md`](packages/kasumi-plugin-path/README.md)
- Store 插件：[`packages/kasumi-plugin-store/README.md`](packages/kasumi-plugin-store/README.md)
- OS 插件：[`packages/kasumi-plugin-os/README.md`](packages/kasumi-plugin-os/README.md)
- Log 插件：[`packages/kasumi-plugin-log/README.md`](packages/kasumi-plugin-log/README.md)
