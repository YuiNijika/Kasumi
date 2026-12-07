import { useCallback, useEffect, useState } from 'react'

import {
  applyPrefs,
  readPrefs,
  savePrefs,
  type ShellPrefs
} from './prefs'

export function useShellPrefs(): {
  prefs: ShellPrefs
  updatePrefs: (patch: Partial<ShellPrefs>) => void
} {
  const [prefs, setPrefs] = useState<ShellPrefs>(() => readPrefs())

  useEffect(() => {
    const media = window.matchMedia('(prefers-color-scheme: dark)')
    const sync = (): void => {
      applyPrefs(prefs)
      savePrefs(prefs)
    }
    sync()
    media.addEventListener('change', sync)
    return () => media.removeEventListener('change', sync)
  }, [prefs])

  const updatePrefs = useCallback((patch: Partial<ShellPrefs>): void => {
    setPrefs((current) => ({ ...current, ...patch }))
  }, [])

  return { prefs, updatePrefs }
}
