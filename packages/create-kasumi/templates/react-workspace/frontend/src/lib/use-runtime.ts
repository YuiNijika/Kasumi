import { useCallback, useEffect, useRef, useState } from 'react'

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

export function useRuntime(): {
  runtime: RuntimeSnapshot
  isRefreshing: boolean
  refresh: () => void
} {
  const [runtime, setRuntime] = useState<RuntimeSnapshot>(connecting)
  const [isRefreshing, setIsRefreshing] = useState(false)
  const isMounted = useRef(true)

  useEffect(() => {
    isMounted.current = true
    return () => {
      isMounted.current = false
    }
  }, [])

  const refresh = useCallback((): void => {
    setIsRefreshing(true)
    setRuntime(connecting)

    void Promise.all([KSM.ping(), KSM.get(), KSM.app.getInfo()])
      .then(([pong, capabilities, app]) => {
        if (!pong.pong) {
          throw new Error('宿主返回了无效的连接检查结果。')
        }
        if (!isMounted.current) {
          return
        }
        setRuntime({
          phase: 'ready',
          message: '桥接可用，命令与权限已同步。',
          app,
          capabilities
        })
      })
      .catch((error: unknown) => {
        if (!isMounted.current) {
          return
        }
        setRuntime({
          phase: 'error',
          message:
            error instanceof Error ? error.message : '连接宿主失败。',
          app: null,
          capabilities: null
        })
      })
      .finally(() => {
        if (isMounted.current) {
          setIsRefreshing(false)
        }
      })
  }, [])

  useEffect(() => {
    if (!new URLSearchParams(window.location.search).has('smoke')) {
      refresh()
    }
  }, [refresh])

  return { runtime, isRefreshing, refresh }
}
