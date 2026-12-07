<script setup lang="ts">
import { computed } from 'vue'

import { STYLE_LABELS, type ShellPrefs } from '../lib/prefs'
import type { RuntimeSnapshot } from '../lib/use-runtime'

const props = defineProps<{ runtime: RuntimeSnapshot; prefs: ShellPrefs }>()

const rows = computed(() => {
  const app = props.runtime.app
  return [
    { label: '应用', value: app?.name ?? '—' },
    { label: '版本', value: app?.version ?? '—' },
    { label: '平台', value: app?.platform ?? '—' },
    { label: '语言', value: app?.language ?? '—' },
    { label: '宿主', value: 'Kasumi' },
    {
      label: '外观',
      value: `${STYLE_LABELS[props.prefs.style]} · ${
        props.prefs.density === 'compact' ? '紧凑' : '标准'
      }`
    }
  ]
})
</script>

<template>
  <section class="ui-card" aria-label="应用信息">
    <div class="ui-card-head">
      <h2 class="ui-card-title">应用信息</h2>
      <span class="ui-card-note">Runtime</span>
    </div>
    <ul class="ui-list">
      <li v-for="row in rows" :key="row.label" class="ui-list-item">
        <span class="ui-key">{{ row.label }}</span>
        <span class="ui-value">{{ row.value }}</span>
      </li>
    </ul>
  </section>
</template>
