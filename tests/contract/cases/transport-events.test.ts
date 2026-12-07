import { KSMWebMessageTransport } from '../../../frontend/src/bridge/transport';
import type {
  KSMEvent,
  KSMResponse
} from '../../../frontend/src/bridge/types';

type MessageListener<T> = (event: MessageEvent<T>) => void;

class FakeMessageTarget<T> {
  private readonly listeners = new Set<MessageListener<T>>();

  public addEventListener(type: string, listener: MessageListener<T>): void {
    if (type === 'message') {
      this.listeners.add(listener);
    }
  }

  public removeEventListener(type: string, listener: MessageListener<T>): void {
    if (type === 'message') {
      this.listeners.delete(listener);
    }
  }

  public dispatch(event: MessageEvent<T>): void {
    for (const listener of this.listeners) {
      listener(event);
    }
  }

  public listenerCount(): number {
    return this.listeners.size;
  }
}

class FakeWindow extends FakeMessageTarget<unknown> {
  public readonly location = { origin: 'https://app.local' };
}

const originalWindowDescriptor = Object.getOwnPropertyDescriptor(
  globalThis,
  'window'
);

const event: KSMEvent = {
  type: 'event',
  event: 'window.resized',
  payload: { width: 800, height: 600 }
};

export function runTransportEventCases(): void {
  const windowTarget = new FakeWindow();
  Object.defineProperty(globalThis, 'window', {
    configurable: true,
    value: windowTarget
  });

  try {
    runWebViewChannelCase(windowTarget);
    runWindowChannelCase(windowTarget);
  } finally {
    if (originalWindowDescriptor) {
      Object.defineProperty(globalThis, 'window', originalWindowDescriptor);
    } else {
      Reflect.deleteProperty(globalThis, 'window');
    }
  }
}

function runWebViewChannelCase(windowTarget: FakeWindow): void {
  const webViewMessages = new FakeMessageTarget<string>();
  const webView = {
    postMessage: (_message: string): void => undefined,
    addEventListener: (
      type: 'message',
      listener: MessageListener<string>
    ): void => {
      webViewMessages.addEventListener(type, listener);
    },
    removeEventListener: (
      type: 'message',
      listener: MessageListener<string>
    ): void => {
      webViewMessages.removeEventListener(type, listener);
    }
  };

  const transport = new KSMWebMessageTransport(webView);
  const received: KSMEvent[] = [];
  const unsubscribe = transport.onMessage((message) => {
    if (message.type === 'event') {
      received.push(message);
    }
  });

  webViewMessages.dispatch({
    data: JSON.stringify(event)
  } as MessageEvent<string>);
  windowTarget.dispatch({
    data: JSON.stringify(event),
    origin: 'https://app.local',
    source: windowTarget
  } as unknown as MessageEvent<unknown>);

  if (received.length !== 1 || received[0]?.event !== event.event) {
    throw new Error('The transport did not use the WebView channel exclusively.');
  }
  if (windowTarget.listenerCount() !== 0) {
    throw new Error('The transport registered a redundant window listener.');
  }

  unsubscribe();
  if (webViewMessages.listenerCount() !== 0) {
    throw new Error('The transport did not remove its WebView listener.');
  }
}

function runWindowChannelCase(windowTarget: FakeWindow): void {
  const transport = new KSMWebMessageTransport({
    postMessage: (_message: string): void => undefined
  });
  const events: KSMEvent[] = [];
  const responses: KSMResponse<unknown>[] = [];
  const unsubscribe = transport.onMessage((message) => {
    if (message.type === 'event') {
      events.push(message);
    } else {
      responses.push(message);
    }
  });

  const payload = JSON.stringify(event);
  windowTarget.dispatch({
    data: payload,
    origin: 'https://evil.example',
    source: windowTarget
  } as unknown as MessageEvent<unknown>);
  windowTarget.dispatch({
    data: payload,
    origin: 'https://app.local',
    source: windowTarget
  } as unknown as MessageEvent<unknown>);
  windowTarget.dispatch({
    data: payload,
    origin: 'https://app.local',
    source: null
  } as unknown as MessageEvent<unknown>);

  if (events.length !== 1 || events[0]?.event !== event.event) {
    throw new Error('The transport did not isolate same-origin window events.');
  }

  const largeText = 'x'.repeat(200 * 1024);
  windowTarget.dispatch({
    data: JSON.stringify({
      type: 'response',
      id: 'large-result',
      ok: true,
      data: { text: largeText }
    }),
    origin: 'https://app.local',
    source: windowTarget
  } as unknown as MessageEvent<unknown>);
  const largeResponse = responses[0];
  const largeData =
    largeResponse?.ok === true
      ? (largeResponse.data as { text?: string })
      : undefined;
  if (
    responses.length !== 1 ||
    largeResponse?.ok !== true ||
    largeData?.text !== largeText
  ) {
    throw new Error('The transport rejected a valid large response.');
  }

  unsubscribe();
  if (windowTarget.listenerCount() !== 0) {
    throw new Error('The transport did not remove all window listeners.');
  }
}
