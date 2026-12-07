import { onMounted, onUnmounted, ref } from 'vue'

import { KSM } from 'kasumi-bridge'
import type { KSMAppInfo, KSMCapabilities } from 'kasumi-bridge'

export interface RuntimeSnapshot {
  phase: 'connecting' | 'ready' | 'error'
  message: string
  app: KSMAppInfo | null
  capabilities: KSMCapabilities | null
}

const connecting: RuntimeSnapshot = {
  phase: 'connecting',
  message: '正在连接宿主…',
  app: null,
  capabilities: null
}

export function useRuntime() {
  const runtime = ref<RuntimeSnapshot>(connecting)
  const isRefreshing = ref(false)
  let isMounted = true

  async function refresh(): Promise<void> {
    isRefreshing.value = true
    runtime.value = connecting

    try {
      const [pong, capabilities, app] = await Promise.all([
        KSM.ping(),
        KSM.get(),
        KSM.app.getInfo()
      ])
      if (!pong.pong) {
        throw new Error('宿主返回了无效的连接检查结果。')
      }
      if (!isMounted) {
        return
      }
      runtime.value = {
        phase: 'ready',
        message: '桥接可用，命令与权限已同步。',
        app,
        capabilities
      }
    } catch (error) {
      if (!isMounted) {
        return
      }
      runtime.value = {
        phase: 'error',
        message: error instanceof Error ? error.message : '连接宿主失败。',
        app: null,
        capabilities: null
      }
    } finally {
      if (isMounted) {
        isRefreshing.value = false
      }
    }
  }

  onMounted(() => {
    isMounted = true
    if (!new URLSearchParams(window.location.search).has('smoke')) {
      void refresh()
    }
  })
  onUnmounted(() => {
    isMounted = false
  })

  return { runtime, isRefreshing, refresh }
}
