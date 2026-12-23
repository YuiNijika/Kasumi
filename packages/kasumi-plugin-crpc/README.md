# kasumi-plugin-crpc

Kasumi cRPC 插件包，再导出 `kasumi-bridge/crpc` 的 `request` 方法，并提供 `PLUGIN_ID`。

```ts
import { request, PLUGIN_ID } from "kasumi-plugin-crpc";

const result = await request({
  method: "POST",
  path: "/xbase/mods",
  body: { page: 1 }
});
```

`crpc.request` 仅 Windows 支持，需在 `kasumi.config.json` 的 `windows.cRPC` 中配置 `enabled`、`baseUrl` 与 32 字节 base64 `key`，并在 `permissions` 中包含 `crpc.request`。
