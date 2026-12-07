import type {
  KSMEvent,
  KSMResponse,
  KSMTransport
} from './types.js';

export const MAX_MESSAGE_BYTES = 64 * 1024;
export const MAX_RESPONSE_BYTES = 2 * 1024 * 1024;

interface KSMWebView {
  postMessage(message: string): void;
  addEventListener?(
    type: 'message',
    listener: (event: MessageEvent<string>) => void
  ): void;
  removeEventListener?(
    type: 'message',
    listener: (event: MessageEvent<string>) => void
  ): void;
  onmessage?: ((event: MessageEvent<string>) => void) | null;
}

declare global {
  interface Window {
    chrome?: {
      webview?: KSMWebView;
    };
    ksm?: KSMWebView;
  }
}

export class KSMWebMessageTransport implements KSMTransport {
  private readonly webview: KSMWebView;

  public constructor(webview?: KSMWebView) {
    const resolvedWebview = webview ?? window.chrome?.webview ?? window.ksm;
    if (
      !resolvedWebview ||
      typeof resolvedWebview.postMessage !== 'function'
    ) {
      throw new Error('Kasumi WebView transport is unavailable.');
    }
    this.webview = resolvedWebview;
  }

  public send(message: Parameters<KSMTransport['send']>[0]): void {
    const payload = JSON.stringify(message);
    if (new TextEncoder().encode(payload).byteLength > MAX_MESSAGE_BYTES) {
      const error = new Error('Kasumi messages must not exceed 64KB.');
      error.name = 'INVALID_ARGS';
      throw error;
    }
    this.webview.postMessage(payload);
  }

  public onMessage(
    listener: (message: KSMResponse<unknown> | KSMEvent) => void
  ): () => void {
    const handlePayload = (data: unknown): void => {
      if (typeof data !== 'string') {
        return;
      }
      if (new TextEncoder().encode(data).byteLength > MAX_RESPONSE_BYTES) {
        return;
      }
      try {
        const message = JSON.parse(data) as KSMResponse<unknown> | KSMEvent;
        if (message.type !== 'response' && message.type !== 'event') {
          return;
        }
        listener(message);
      } catch {
        return;
      }
    };
    const handleWebViewMessage = (event: MessageEvent<string>): void => {
      handlePayload(event.data);
    };
    const windowTarget = typeof window === 'undefined' ? undefined : window;
    const documentOrigin = windowTarget?.location?.origin;
    const handleWindowMessage = (event: MessageEvent<unknown>): void => {
      if (windowTarget && event.source !== windowTarget) {
        return;
      }
      // 只有当前文档来源的消息可信，避免被同窗口注入的脚本伪造宿主响应
      if (documentOrigin !== undefined && event.origin !== documentOrigin) {
        return;
      }
      handlePayload(event.data);
    };
    const addWebViewListener = this.webview.addEventListener;
    const hasWebViewMessages = typeof addWebViewListener === 'function';
    const hasOnMessage = 'onmessage' in this.webview;
    // 宿主通道存在时不再监听 window，避免两份通道同时投递同一响应
    if (hasWebViewMessages) {
      this.webview.addEventListener?.('message', handleWebViewMessage);
    } else if (hasOnMessage) {
      this.webview.onmessage = handleWebViewMessage;
    } else {
      windowTarget?.addEventListener('message', handleWindowMessage);
    }
    return (): void => {
      if (hasWebViewMessages) {
        this.webview.removeEventListener?.('message', handleWebViewMessage);
      } else if (hasOnMessage) {
        this.webview.onmessage = null;
      } else {
        windowTarget?.removeEventListener('message', handleWindowMessage);
      }
    };
  }
}
