import { KSM } from '../bridge/ksm.js';
import {
  assertBoundedString,
  assertJsonValue,
  assertTimeout
} from './guards.js';
import type {
  KSMCRpcHeader,
  KSMCRpcRequestArgs,
  KSMCRpcResponse,
  KSMJsonValue
} from '../bridge/types.js';

const CRPC_METHODS = new Set(['GET', 'POST']);
const CRPC_DEFAULT_TIMEOUT_MS = 30000;

function assertCrpcPath(value: unknown): asserts value is string {
  assertBoundedString(value, 'path', 2048);
  if (
    !value.startsWith('/') ||
    value.includes('..') ||
    value.includes('://') ||
    /[\u0000-\u0020\u007f]/.test(value)
  ) {
    throw new TypeError('path must be an absolute cRPC path starting with /.');
  }
}

function assertCrpcHeaders(value: unknown): asserts value is KSMCRpcHeader[] {
  if (!Array.isArray(value) || value.length > 32) {
    throw new TypeError('headers must contain at most 32 items.');
  }
  for (const [index, header] of value.entries()) {
    if (typeof header !== 'object' || header === null || Array.isArray(header)) {
      throw new TypeError(`headers[${index}] must be an object.`);
    }
    const record = header as Record<string, unknown>;
    assertBoundedString(record.name, `headers[${index}].name`, 128);
    if (/[\r\n:]/.test(record.name)) {
      throw new TypeError(`headers[${index}].name is invalid.`);
    }
    assertBoundedString(record.value, `headers[${index}].value`, 8192, true);
  }
}

export async function request<T = KSMJsonValue>(
  args: KSMCRpcRequestArgs
): Promise<KSMCRpcResponse<T>> {
  if (typeof args !== 'object' || args === null || Array.isArray(args)) {
    throw new TypeError('args must be an object.');
  }
  assertCrpcPath(args.path);
  const method = args.method ?? 'POST';
  if (typeof method !== 'string' || !CRPC_METHODS.has(method)) {
    throw new TypeError('method must be GET or POST.');
  }
  if (args.headers !== undefined) {
    assertCrpcHeaders(args.headers);
  }
  if (args.body !== undefined) {
    assertJsonValue(args.body, 'body');
  }
  if (args.timeoutMs !== undefined) {
    assertTimeout(args.timeoutMs, 'timeoutMs');
  }
  const payload: KSMCRpcRequestArgs = {
    method: method as 'GET' | 'POST',
    path: args.path,
    ...(args.headers !== undefined ? { headers: args.headers } : {}),
    ...(args.body !== undefined ? { body: args.body } : {}),
    ...(args.timeoutMs !== undefined ? { timeoutMs: args.timeoutMs } : {})
  };
  return KSM.invoke<KSMCRpcResponse<T>, KSMCRpcRequestArgs>(
    'crpc.request',
    payload,
    args.timeoutMs ?? CRPC_DEFAULT_TIMEOUT_MS
  );
}
