# kasumi-plugin-http

> 使用 Kasumi HTTPS 下载插件的独立 TypeScript 入口。

## 安装

```bash
pnpm add kasumi-bridge kasumi-plugin-http
```

## 用法

```ts
import { KSM } from "kasumi-bridge";
import { download } from "kasumi-plugin-http";

KSM.init();

const result = await download({
  url: "https://example.com/archive.zip",
  path: "app://data/archive.zip"
});

console.log(result.bytes);
```

下载只接受 HTTPS 和可写虚拟路径。`overwrite` 默认关闭，取消和超时继续复用请求链路。
`KSM.http` 继续作为兼容入口。

通用请求、可取消传输和隔离 CookieJar 使用 `request`、`startTransfer` 和
`cookies`。`onTransferProgress`、`onTransferCompleted` 与
`onTransferFailed` 订阅传输事件。

JSON 请求增强方法复用 `http.request` 的校验、超时和取消语义：

```ts
import { getJson, postJson, requestJson } from "kasumi-plugin-http";

const status = await getJson<{ ok: boolean }>({
  url: "https://example.com/api/status"
});
const updated = await postJson(
  { url: "https://example.com/api/settings", value: { compact: true } }
);
const custom = await requestJson({
  url: "https://example.com/api/custom",
  method: "POST",
  body: { kind: "text", text: "raw-body" }
});
```

`getJson` 固定 `GET`，`postJson` 固定 `POST` 并将 `value` 编码为 JSON body；
`requestJson` 接受除 `response` 外的请求参数并固定 `response: "json"`。三者只在响应
`body.kind === "json"` 时返回 `{ status, headers, data }`，否则抛出错误；HTTP 状态码
原样返回，由调用方判断是否成功。
