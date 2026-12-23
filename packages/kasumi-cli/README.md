# kasumi-cli

Kasumi 应用项目的构建与开发入口。生成项目通过根目录 `package.json` 调用它：

```bash
pnpm ksm dev
pnpm ksm build --windows
pnpm ksm build --android
pnpm ksm build --all
pnpm ksm package --all
pnpm ksm doctor
```

CLI 只读取项目内的 `kasumi.config.json`、`frontend/`、`windows/`、`android/` 和
`vendor/`，不会修改或复制 Kasumi 框架源码。

## 前端框架

CLI 读取根 `package.json` 中的 `frontend:dev` 和 `frontend:build` 脚本启动或构建前端。
内置识别以下框架，并把静态产物统一到 `frontend/dist/`：

| 依赖 | 开发地址 | 原始输出 |
| --- | --- | --- |
| Vite | `http://localhost:5173/index.html` | `frontend/dist/` |
| Next.js | `http://localhost:5173/` | `frontend/out/` |
| Nuxt | `http://localhost:5173/` | `frontend/.output/public/` |

旧版只包含 `frontend/vite.config.ts`、没有上述脚本的 Vite 项目继续使用兼容路径。
包管理器按 `packageManager` 字段或项目锁文件选择 `pnpm`、`npm` 或 `yarn`。

Next.js 与 Nuxt 的静态 HTML 包含框架生成的启动脚本。CLI 在缺失 CSP 时向
`frontend/dist/index.html` 注入 `script-src 'self' 'unsafe-inline'` 和
`style-src 'self' 'unsafe-inline'`，避免 Android WebView 出现空白页；现有 CSP 不会被
重复覆盖。导航、命令 allowlist、来源校验和虚拟路径限制仍由宿主执行。

## 开发启动

`ksm dev` 只启动前端开发服务器，不再先执行一次前端生产构建。仅当旧项目模板缺少
`KASUMI_DEV_MODE` 且没有可复用 `frontend/dist/index.html` 时执行一次兼容构建。
Windows 开发宿主使用独立目录 `.ksm/dev/windows/`，WebView2 用户数据放在
`.ksm/dev/webview2/`，不会覆盖 `.ksm/dist/windows/` 下的应用产物。

`ksm dev --windows` 会监听 `kasumi.config.json`（或 `--config` 指定的文件）、`windows/`
和 `extensions/`。保存 Windows 后端源码、扩展清单或配置后，CLI 会防抖并串行重建
开发宿主，成功后重启应用；配置语法错误或编译失败时会保留当前应用，或恢复重建前的
可执行文件。前端文件仍由 Vite、Next.js 或 Nuxt 的开发服务器热更新，不触发原生重建。

CLI 把 CMake 配置参数与 `CMakeCache.txt` 对照，缓存一致时直接执行增量构建。vcpkg
安装目录固定在 `.ksm/vcpkg/installed/`；下载缓存、二进制包缓存和 registry 缓存默认放在
用户级共享目录 `%LOCALAPPDATA%/Kasumi/Cache/vcpkg/`（可用 `KASUMI_CACHE_DIR` 覆盖），
不同项目复用同一份工具与已编译依赖，只有缺失、版本不匹配或校验失败时才重新下载。共享
缓存不可写时自动回退到项目内 `.ksm/vcpkg/`。

首次使用共享缓存时会自动发现并复用已有资源：同机其他 Kasumi 项目的
`.ksm/vcpkg/downloads` 与 `.ksm/vcpkg/archives`、当前项目遗留缓存、`VCPKG_ROOT/downloads`
以及 Visual Studio 自带 vcpkg 的 `downloads`。可通过 `KASUMI_VCPKG_SEED_DIRS`（分号分隔）
追加自定义下载目录。vcpkg 下载工具时先按文件名与 SHA512 在 seed 目录中查找并硬链接或复制，
命中后不再请求网络；网络下载增加默认 15 秒无数据停滞超时（`KASUMI_VCPKG_STALL_TIMEOUT_MS`）
和 10 分钟总超时（`KASUMI_VCPKG_TIMEOUT_MS`），避免镜像不可达时长时间卡住。依赖只在首次
配置或清单变化时安装，后续启动不会重复拉取。

开发进程记录在 `.ksm/dev/state.json`。下一次 `ksm dev` 会先清理本项目遗留的 Windows
宿主和占用 `5173` 端口的项目开发服务器，避免旧进程锁住 EXE 或让新 Vite 实例误连旧
服务。`Ctrl+C` 和正常退出都会清理记录。

## 前置条件

- Node.js 20 或更高版本
- Windows 构建需要 CMake、Visual Studio C++ 工具链和 vcpkg
- Android 构建需要 JDK 21、Android SDK；项目自带 Gradle Wrapper
- Android 开发运行还需要 `adb`

Windows SDK 的 CMake package 依赖 `nlohmann-json` 与 `unofficial-webview2`。CLI
依次从 `CMAKE_TOOLCHAIN_FILE`、`VCPKG_ROOT` 和 Visual Studio 自带的 vcpkg 中查找
toolchain，并按项目内的 `windows/vcpkg.json` 安装依赖。vcpkg 的 registries、二进制
缓存和下载缓存优先使用用户级共享缓存；若用户目录因加密或权限不可写，自动回退到项目
`.ksm/vcpkg/`，不会阻塞构建。

Windows 批处理入口统一交给 `cmd.exe` 启动，因此 pnpm、Gradle Wrapper 等项目脚本
不依赖 Node 的 `shell` 选项。Android 构建优先使用项目自带 Wrapper，只有 Wrapper
缺失时才查找系统 Gradle。

## 配置

项目配置包含 Windows 与 Android 各自的包名、版本和命令 allowlist。Windows 还可设置
可选的 `decorations` 布尔值，默认 `true`；设为 `false` 会隐藏原生标题栏。
`windows.window` 可设置初始尺寸 `width` / `height`、最小尺寸 `minWidth` / `minHeight`
和最大尺寸 `maxWidth` / `maxHeight`；最大值为 `0` 表示不限制，尺寸单位是 DIP。
`windows.errorPage` 可设置 WebView2 初始化失败或导航失败面板的背景、卡片、边框、文字、
强调色以及标题和提示文本；颜色接受 `#RRGGBB` 或 `#AARRGGBB`。
`windows.crash` 可设置原生崩溃处理：`enabled` 控制是否捕获未处理异常，`dialog` 控制是否
弹出崩溃对话框，`stackTrace` 控制崩溃日志是否输出寄存器、调用栈与已加载模块；三项默认
均为 `true`，CLI 会把它们透传为 CMake 变量 `KASUMI_CRASH_ENABLED`、`KASUMI_CRASH_DIALOG`
和 `KASUMI_CRASH_STACK_TRACE`。
`commands` 使用 `"all"` 时会按平台协议矩阵展开全部命令；显式数组仍会拒绝未知字段、非法包名、
非 SemVer 版本、未知命令和跨平台命令，并要求包含 `ping` 与 `capabilities.query`。
Android 不接受 `decorations` 字段，但可通过 `android.webview` 配置 WebView 入口：

`windows.cRPC` 可设置 cRPC 加密后端模式：`enabled` 控制是否启用，`baseUrl` 为 HTTPS
基址，`key` 为 base64 编码的 32 字节 AES-256 密钥；启用时 CLI 会把
`KASUMI_CRPC_ENABLED`、`KASUMI_CRPC_BASE_URL`、`KASUMI_CRPC_KEY` 透传给 CMake，并
要求 `permissions` 包含 `crpc.request`。

```json
{
  "android": {
    "webview": {
      "productionEntry": "https://app.local/index.html",
      "developmentEntries": [
        "http://localhost:5173/index.html",
        "http://localhost:5173/",
        "http://localhost:5173"
      ],
      "supportedHtmlFiles": ["index.html"]
    }
  }
}
```

三项可省略，默认值与上例相同。`developmentEntries` 是 CLI 开发 URL 与 Android debug
入口的唯一允许列表；Vite 选择生产 HTML 文件对应的入口，Next.js 与 Nuxt 选择 `/` 或
无路径入口。生产入口、开发 HTML 入口必须出现在 `supportedHtmlFiles` 中，且开发列表
必须包含生产入口使用的 HTML 文件。配置会注入 Gradle `KSM_WEBVIEW_*` BuildConfig。

图标写在根级 `icons`，也可以在各平台 `icons` 中覆盖：

```json
{
  "icons": {
    "window": "icons/icon.ico",
    "tray": "icons/icon.ico",
    "installer": "icons/icon.ico",
    "android": "icons/android.png"
  }
}
```

Windows 的 `window`、`tray`、`installer` 只接受 `.ico`；Android 的 `android` 只接受
方形 `.png`。图标必须位于项目目录内，CLI 会在构建前校验扩展名与存在性。

`doctor` 使用与实际构建相同的框架识别逻辑。Next.js 与 Nuxt 项目只需要存在
`frontend/`、`frontend:dev` 和 `frontend:build`，不再误报缺少根级
`frontend/index.html`。Android release signing 在 `doctor` 中是提示项，不影响普通
debug 构建。

## 发布包

`ksm build` 输出可直接运行或调试的产物，`ksm package` 输出可分发包。两者都位于项目
`.ksm/dist/` 下：

| 命令 | 产物 |
| --- | --- |
| `ksm package --windows` | `.ksm/dist/packages/<packageName>-<version>-windows.zip` |
| `ksm package --android` | `.ksm/dist/packages/<packageName>-<version>-android.apk` |
| `ksm package --all` | 同时生成两个平台产物 |

Windows ZIP 默认包含 EXE 和 `README.txt`。传入 `--external-web` 会把
`frontend/dist/` 复制为旁边的 `web/`；传入 `--with-webview2-loader` 会在 Loader
可用时附带 `WebView2Loader.dll`。未启用外置 Web 时，资源继续嵌入 EXE。

Android release 构建读取四个签名变量：

```text
KASUMI_ANDROID_KEYSTORE
KASUMI_ANDROID_KEYSTORE_PASSWORD
KASUMI_ANDROID_KEY_ALIAS
KASUMI_ANDROID_KEY_PASSWORD
```

缺少任一项会在 Gradle 启动前失败。CLI 优先使用 `APKSIGNER`，否则从
`ANDROID_HOME` 或 `ANDROID_SDK_ROOT` 的 `build-tools` 中选择数值版本最高的
`apksigner`。只有 `apksigner verify` 通过后，APK 才会复制到 `.ksm/dist/packages/`。

### Windows 安装器

`ksm package --windows` 默认生成可运行的 Windows ZIP；通过根级 `bundle` 可额外生成安装器。
`windowsInstaller` 支持字符串 `"nsis"` / `"msi"` / `"inno"`，也支持对象配置单个安装器；
`windowsInstallers` 可定义多个命名方案，在同一次打包中输出多个安装器：

```json
{
  "bundle": {
    "windowsInstallers": [
      {
        "id": "modern",
        "type": "nsis",
        "installDir": "$PROGRAMFILES64\\MusicStorm",
        "allowChangeInstallDir": true,
        "perMachine": true,
        "desktopShortcut": true,
        "startMenuShortcut": true,
        "runAfterInstall": true,
        "licenseFile": "assets/license.txt",
        "style": {
          "theme": "modern",
          "title": "安装 Music Storm",
          "brandText": "MusicStorm",
          "welcomeText": "欢迎安装 Music Storm",
          "icon": "icons/installer.ico",
          "headerImage": "assets/header.bmp",
          "sidebarImage": "assets/side.bmp"
        }
      },
      {
        "id": "slim",
        "type": "inno",
        "allowChangeInstallDir": false,
        "perMachine": false,
        "style": { "theme": "minimal" }
      }
    ]
  }
}
```

| 字段 | 说明 |
| --- | --- |
| `type` | `nsis`、`msi`（WiX `candle`/`light`）或 `inno`（`iscc`） |
| `id` | 可选方案名，用于输出文件名与 `--installer <id>` 选择 |
| `installDir` | 默认安装目录模板；NSIS 使用 `$PROGRAMFILES64` 等变量，Inno 使用 `{autopf}` / `{localappdata}`，MSI 解析常见前缀后生成目录树 |
| `allowChangeInstallDir` | 是否显示可选安装位置页面；不指定时 NSIS/Inno 默认开启，MSI 默认关闭 |
| `perMachine` | `true` 全机安装（管理员），`false` 当前用户安装；默认 `true` |
| `desktopShortcut` / `startMenuShortcut` | 是否创建桌面/开始菜单快捷方式 |
| `runAfterInstall` | 安装完成页是否提供运行应用（NSIS/Inno） |
| `licenseFile` | 项目内许可文本文件（NSIS/Inno） |
| `style` | `theme` 为 `modern` / `compact` / `minimal`；Inno 支持 `appearance`（`light` / `dark` / `dynamic`）与 `WizardStyle=modern dark`；NSIS 支持 `font`、`backgroundColor`、`foregroundColor`；支持 `title`、`brandText`、`welcomeText`、`icon`、`headerImage`、`sidebarImage`、`wizardImage` |

`--installer <type|id>` 可在命令行只构建某个类型或指定 `id` 的方案；`windowsInstaller` 与
`windowsInstallers` 不能同时使用。未指定 `id` 时会使用旧版不带后缀的安装器文件名。

## 开发服务器与来源

Windows 与 Android 生产宿主只接受 `https://app.local`。Android 开发入口与 HTML 白名单
由 `android.webview` 提供；开发 origin 只在 Windows `dev` 或 Android debug APK 中开放。
Android WebView 遇到非应用导航会直接取消，不会绕过白名单启动外部 Activity。

POSIX 下 CLI 以独立进程组启动前端开发服务器，退出时终止整个进程组，避免 Vite、
Next.js 或 Nuxt 的包管理器子进程残留。Windows 使用 `taskkill /T /F` 终止进程树。

常见失败行为：

| 现象 | 根因 | 处理 |
| --- | --- | --- |
| `Android release signing requires` | 签名变量缺失 | 补齐四个环境变量 |
| `apksigner was not found` | Android build-tools 不完整 | 安装 build-tools 或设置 `APKSIGNER` |
| `External web assets were not produced` | 外置 Web 构建失败 | 检查 CMake 的 `web/` 输出后重新打包 |
| `frontend entry` 为 missing | 项目缺少 `frontend/` | 恢复前端目录或重新初始化项目 |
| `Development port 5173 is already in use` | 端口被非本项目进程占用 | 停止占用进程后重新运行 `ksm dev` |
| `not listed in android.webview.developmentEntries` | CLI 生成的开发 URL 不在配置允许列表 | 补齐对应入口，或调整 `productionEntry` 与白名单 |
