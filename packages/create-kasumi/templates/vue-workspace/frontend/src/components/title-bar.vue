<script setup lang="ts">
import { computed, onUnmounted, ref, watch } from 'vue'

import Icon from './icon.vue'
import type { PageMeta } from '../lib/navigation'
import {
  ACCENTS,
  resolveTheme,
  type ShellPrefs,
  type ShellTheme
} from '../lib/prefs'

const props = defineProps<{
  appName: string
  page: PageMeta
  platform: string
  prefs: ShellPrefs
  isRefreshing: boolean
}>()

const emit = defineEmits<{
  'update-prefs': [patch: Partial<ShellPrefs>]
  refresh: []
}>()

const themeOrder: ShellTheme[] = ['system', 'light', 'dark']
const themeLabels: Record<ShellTheme, string> = {
  system: '跟随系统',
  light: '浅色',
  dark: '深色'
}

const isPaletteOpen = ref(false)
const paletteRef = ref<HTMLElement | null>(null)

const isCompact = computed(() => props.prefs.density === 'compact')
const themeIcon = computed(() => {
  if (props.prefs.theme === 'system') {
    return 'monitor'
  }
  return resolveTheme(props.prefs.theme) === 'dark' ? 'moon' : 'sun'
})
const nextTheme = computed<ShellTheme>(() => {
  const index = themeOrder.indexOf(props.prefs.theme)
  return themeOrder[(index + 1) % themeOrder.length] ?? 'system'
})
const themeTitle = computed(
  () =>
    `主题：${themeLabels[props.prefs.theme]}，切换到${themeLabels[nextTheme.value]}`
)

function handlePointerDown(event: MouseEvent): void {
  if (paletteRef.value && !paletteRef.value.contains(event.target as Node)) {
    isPaletteOpen.value = false
  }
}

function handleKeyDown(event: KeyboardEvent): void {
  if (event.key === 'Escape') {
    isPaletteOpen.value = false
  }
}

function selectAccent(accent: ShellPrefs['accent']): void {
  emit('update-prefs', { accent })
  isPaletteOpen.value = false
}

watch(isPaletteOpen, (open) => {
  if (open) {
    document.addEventListener('mousedown', handlePointerDown)
    document.addEventListener('keydown', handleKeyDown)
    return
  }
  document.removeEventListener('mousedown', handlePointerDown)
  document.removeEventListener('keydown', handleKeyDown)
})

onUnmounted(() => {
  document.removeEventListener('mousedown', handlePointerDown)
  document.removeEventListener('keydown', handleKeyDown)
})
</script>

<template>
  <header class="app-titlebar">
    <div class="app-brand">
      <span class="app-brand-mark">
        <Icon name="spark" :size="14" />
      </span>
      <span class="app-brand-copy">
        <span class="app-brand-name" translate="no">{{ appName }}</span>
        <span class="app-brand-sub">{{ platform }}</span>
      </span>
    </div>

    <span class="app-kicker" aria-hidden="true">{{ page.label }}</span>

    <div class="app-titlebar-actions">
      <button
        type="button"
        class="app-icon-button"
        title="刷新宿主状态"
        aria-label="刷新宿主状态"
        :disabled="isRefreshing"
        @click="emit('refresh')"
      >
        <Icon name="refresh" :size="15" />
      </button>

      <div ref="paletteRef" class="app-palette" :data-open="isPaletteOpen">
        <button
          type="button"
          class="app-icon-button"
          title="强调色"
          aria-label="强调色"
          aria-haspopup="true"
          :aria-expanded="isPaletteOpen"
          @click="isPaletteOpen = !isPaletteOpen"
        >
          <Icon name="palette" :size="15" />
        </button>
        <div class="app-palette-panel" role="group" aria-label="强调色">
          <span class="app-palette-title">强调色</span>
          <div class="app-palette-grid">
            <button
              v-for="accent in ACCENTS"
              :key="accent.id"
              type="button"
              class="app-swatch"
              :data-accent-option="accent.id"
              :title="accent.label"
              :aria-label="accent.label"
              :aria-pressed="prefs.accent === accent.id"
              @click="selectAccent(accent.id)"
            />
          </div>
        </div>
      </div>

      <button
        type="button"
        class="app-icon-button"
        data-role="density"
        :title="isCompact ? '展开侧栏' : '收起侧栏'"
        :aria-label="isCompact ? '展开侧栏' : '收起侧栏'"
        :aria-pressed="isCompact"
        @click="
          emit('update-prefs', {
            density: isCompact ? 'classic' : 'compact'
          })
        "
      >
        <Icon name="panel" :size="15" />
      </button>
      <button
        type="button"
        class="app-icon-button"
        :title="themeTitle"
        :aria-label="themeTitle"
        @click="emit('update-prefs', { theme: nextTheme })"
      >
        <Icon :name="themeIcon" :size="15" />
      </button>
    </div>
  </header>
</template>
