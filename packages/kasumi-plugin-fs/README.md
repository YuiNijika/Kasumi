# kasumi-plugin-fs

> 使用 Kasumi 沙箱虚拟文件系统插件的独立 TypeScript 入口。

## 安装

```bash
pnpm add kasumi-bridge kasumi-plugin-fs
```

## 用法

```ts
import { KSM } from "kasumi-bridge";
import { readText, writeText } from "kasumi-plugin-fs";

KSM.init();

await writeText({
  path: "app://data/example.txt",
  content: "hello"
});

const text = await readText({ path: "app://data/example.txt" });
```

这个包只提供前端调用入口。路径沙箱、权限、命令 allowlist 和平台检查仍由
Windows 或 Android 宿主执行。`KSM.fs` 继续作为兼容入口保留。

`walk` 使用虚拟目录 scope 递归枚举并返回 `{ entries }`；`releaseScope`
释放目录授权。两者都不接受真实路径。

增强方法同样只组合现有原子命令：

```ts
import { ensureDir, readJson, writeJson } from "kasumi-plugin-fs";

await ensureDir({ path: "app://data/config" });
await writeJson({
  path: "app://data/config/app.json",
  value: { locale: "zh-CN", compact: true },
  pretty: true
});
const config = await readJson<{ locale: string; compact: boolean }>({
  path: "app://data/config/app.json"
});
```

`readJson` 遇到超限文件句柄或非法 JSON 会明确失败，不会把大文件内容静默当作内联文本；
`writeJson` 复用 `fs.writeText` 的路径与权限校验；`ensureDir` 等价于
`mkdir({ path, recursive: true })`。
