# kasumi-plugin-global-shortcut

> 注册和注销系统级快捷键。

## 安装

```bash
pnpm add kasumi-bridge kasumi-plugin-global-shortcut
```

## 用法

```ts
import { KSM } from "kasumi-bridge";
import { register, unregister } from "kasumi-plugin-global-shortcut";

KSM.init();

await register({ shortcut: "Ctrl+Shift+K" });
await unregister({ shortcut: "Ctrl+Shift+K" });
```

当前仅在 Windows 宿主提供支持。

Windows 支持 `Ctrl`、`Alt`、`Shift`、`Super` 修饰键，字母、数字、F1 到 F24、
方向键、空格及常见符号键。除单独 F 键外，组合键必须包含 `Ctrl`、`Alt` 或 `Super`。

`onTriggered` 订阅 `globalShortcut.triggered`。热键注册在宿主 UI 线程，并由主窗口
消息循环接收；触发时不会显示、还原或聚焦应用主窗口。重复注册同一快捷键会幂等返回
成功；注册失败返回 `{ registered: false }`。
