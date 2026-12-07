<script setup lang="ts">
import { computed } from 'vue'

import Icon from './icon.vue'
import type { PageId, PageMeta } from '../lib/navigation'
import type { RuntimeSnapshot } from '../lib/use-runtime'

const props = defineProps<{
  pages: PageMeta[]
  active: PageId
  runtime: RuntimeSnapshot
  commandCount: number
  version: string
}>()

const emit = defineEmits<{ navigate: [id: PageId] }>()

const statusText: Record<RuntimeSnapshot['phase'], string> = {
  connecting: '连接中',
  ready: '已连接',
  error: '未连接'
}

const statusTone: Record<RuntimeSnapshot['phase'], string> = {
  connecting: 'warn',
  ready: 'ok',
  error: 'err'
}

const status = computed(() => statusText[props.runtime.phase])
const tone = computed(() => statusTone[props.runtime.phase])
</script>

<template>
  <aside class="app-rail">
    <div class="app-rail-head">导航</div>

    <nav class="app-rail-nav" aria-label="主导航">
      <button
        v-for="page in pages"
        :key="page.id"
        type="button"
        class="app-rail-item"
        :aria-current="page.id === active ? 'page' : undefined"
        :title="page.label"
        @click="emit('navigate', page.id)"
      >
        <Icon :name="page.icon" :size="16" />
        <span class="app-rail-label">{{ page.label }}</span>
        <span
          v-if="page.id === 'capabilities' && commandCount > 0"
          class="app-rail-count"
        >
          {{ commandCount }}
        </span>
      </button>
    </nav>

    <div class="app-rail-foot">
      <div class="app-status" :title="status">
        <span class="app-dot" :data-tone="tone" />
        <span class="app-status-text">{{ status }}</span>
      </div>
      <div class="app-status" :title="version">
        <Icon name="about" :size="13" />
        <span class="app-status-text">{{ version }}</span>
      </div>
    </div>
  </aside>
</template>
