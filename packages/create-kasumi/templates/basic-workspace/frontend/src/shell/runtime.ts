import { KSM } from 'kasumi-bridge'
import type { KSMAppInfo, KSMCapabilities } from 'kasumi-bridge'

export interface RuntimeSnapshot {
  phase: 'connecting' | 'ready' | 'error'
  message: string
  app: KSMAppInfo | null
  capabilities: KSMCapabilities | null
}

export const connecting: RuntimeSnapshot = {
  phase: 'connecting',
  message: '正在连接宿主…',
  app: null,
  capabilities: null
}

export async function fetchRuntime(): Promise<RuntimeSnapshot> {
  const [pong, capabilities, app] = await Promise.all([
    KSM.ping(),
    KSM.get(),
    KSM.app.getInfo()
  ])
  if (!pong.pong) {
    throw new Error('宿主返回了无效的连接检查结果。')
  }
  return {
    phase: 'ready',
    message: '桥接可用，命令与权限已同步。',
    app,
    capabilities
  }
}
