import { onMounted, onUnmounted, ref, watch } from 'vue'

import {
  applyPrefs,
  readPrefs,
  savePrefs,
  type ShellPrefs
} from './prefs'

export function useShellPrefs() {
  const prefs = ref<ShellPrefs>(readPrefs())
  const media = window.matchMedia('(prefers-color-scheme: dark)')

  function sync(): void {
    applyPrefs(prefs.value)
    savePrefs(prefs.value)
  }

  function updatePrefs(patch: Partial<ShellPrefs>): void {
    prefs.value = { ...prefs.value, ...patch }
  }

  watch(prefs, sync, { deep: true, immediate: true })
  onMounted(() => media.addEventListener('change', sync))
  onUnmounted(() => media.removeEventListener('change', sync))

  return { prefs, updatePrefs }
}
