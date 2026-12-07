<script setup lang="ts">
import {
  ACCENTS,
  STYLE_LABELS,
  STYLE_NOTES,
  type ShellDensity,
  type ShellPrefs,
  type ShellStyle,
  type ShellTheme
} from '../lib/prefs'

const props = defineProps<{ prefs: ShellPrefs }>()
const emit = defineEmits<{ 'update-prefs': [patch: Partial<ShellPrefs>] }>()

const accentLabel =
  ACCENTS.find((accent) => accent.id === props.prefs.accent)?.label ??
  '跟随样式'

const styles: ShellStyle[] = ['glass', 'studio', 'paper']
const densities: Array<{ value: ShellDensity; label: string }> = [
  { value: 'classic', label: '标准' },
  { value: 'compact', label: '紧凑' }
]
const themes: Array<{ value: ShellTheme; label: string }> = [
  { value: 'system', label: '跟随系统' },
  { value: 'light', label: '浅色' },
  { value: 'dark', label: '深色' }
]
</script>

<template>
  <section class="ui-card" aria-label="视觉样式">
    <div class="ui-card-head">
      <h2 class="ui-card-title">视觉样式</h2>
      <span class="ui-card-note">{{ STYLE_LABELS[prefs.style] }}</span>
    </div>
    <div class="ui-style-grid">
      <button
        v-for="style in styles"
        :key="style"
        type="button"
        class="ui-style-option"
        :data-style="style"
        :aria-pressed="prefs.style === style"
        @click="emit('update-prefs', { style })"
      >
        <span class="ui-swatch" aria-hidden="true">
          <span class="ui-swatch-rail" />
          <span class="ui-swatch-stage" />
        </span>
        <span class="ui-style-meta">
          <span class="ui-style-name">{{ STYLE_LABELS[style] }}</span>
          <span class="ui-style-desc">{{ STYLE_NOTES[style] }}</span>
        </span>
      </button>
    </div>
  </section>

  <section class="ui-card" aria-label="强调色">
    <div class="ui-card-head">
      <h2 class="ui-card-title">强调色</h2>
      <span class="ui-card-note">{{ accentLabel }}</span>
    </div>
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
        @click="emit('update-prefs', { accent: accent.id })"
      />
    </div>
  </section>

  <section class="ui-card" aria-label="布局与主题">
    <div class="ui-row">
      <span class="ui-row-label">
        <b>侧栏密度</b>
        <span>标准显示名称与计数，紧凑只保留图标。</span>
      </span>
      <div class="ui-seg" role="group" aria-label="侧栏密度">
        <button
          v-for="density in densities"
          :key="density.value"
          type="button"
          :aria-pressed="prefs.density === density.value"
          @click="emit('update-prefs', { density: density.value })"
        >
          {{ density.label }}
        </button>
      </div>
    </div>

    <div class="ui-row">
      <span class="ui-row-label">
        <b>明暗主题</b>
        <span>跟随系统时，系统切换会立即同步。</span>
      </span>
      <div class="ui-seg" role="group" aria-label="明暗主题">
        <button
          v-for="theme in themes"
          :key="theme.value"
          type="button"
          :aria-pressed="prefs.theme === theme.value"
          @click="emit('update-prefs', { theme: theme.value })"
        >
          {{ theme.label }}
        </button>
      </div>
    </div>
  </section>
</template>
