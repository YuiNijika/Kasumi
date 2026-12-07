<script setup lang="ts">
import { computed } from 'vue'

import type { PageId } from '../lib/navigation'
import type { RuntimeSnapshot } from '../lib/use-runtime'

const props = defineProps<{
  runtime: RuntimeSnapshot
  isRefreshing: boolean
}>()

const emit = defineEmits<{
  refresh: []
  navigate: [id: PageId]
}>()

const phaseBadge: Record<
  RuntimeSnapshot['phase'],
  { text: string; tone: string }
> = {
  connecting: { text: '连接中', tone: 'warn' },
  ready: { text: '已连接', tone: 'ok' },
  error: { text: '未连接', tone: 'err' }
}

const badge = computed(() => phaseBadge[props.runtime.phase])
const commandCount = computed(() => props.runtime.capabilities?.commands.length ?? 0)
const permissionCount = computed(
  () => props.runtime.capabilities?.permissions.length ?? 0
)
</script>

<template>
  <div class="ui-metrics">
    <article class="ui-metric">
      <span class="ui-metric-label">Platform</span>
      <strong class="ui-metric-value">
        {{ runtime.capabilities?.platform ?? '—' }}
      </strong>
      <span class="ui-metric-hint">
        {{ runtime.app?.language ?? '等待宿主响应' }}
      </span>
    </article>
    <article class="ui-metric">
      <span class="ui-metric-label">Version</span>
      <strong class="ui-metric-value">{{ runtime.app?.version ?? '—' }}</strong>
      <span class="ui-metric-hint">{{ runtime.app?.name ?? '应用信息' }}</span>
    </article>
    <article class="ui-metric">
      <span class="ui-metric-label">Commands</span>
      <strong class="ui-metric-value">{{ commandCount }}</strong>
      <span class="ui-metric-hint">宿主开放的命令</span>
    </article>
    <article class="ui-metric">
      <span class="ui-metric-label">Permissions</span>
      <strong class="ui-metric-value">{{ permissionCount }}</strong>
      <span class="ui-metric-hint">已授予的权限</span>
    </article>
  </div>

  <section class="ui-card" aria-label="桥接状态">
    <div class="ui-card-head">
      <h2 class="ui-card-title">桥接状态</h2>
      <span class="ui-badge" :data-tone="badge.tone">{{ badge.text }}</span>
    </div>
    <p class="ui-text">{{ runtime.message }}</p>
    <div class="app-stage-actions ui-actions">
      <button
        type="button"
        class="ui-button"
        :disabled="isRefreshing"
        @click="emit('refresh')"
      >
        {{ isRefreshing ? '检查中…' : '重新检查' }}
      </button>
      <button
        type="button"
        class="ui-button"
        @click="emit('navigate', 'capabilities')"
      >
        查看能力
      </button>
    </div>
  </section>

  <section class="ui-card" aria-label="继续开发">
    <div class="ui-card-head">
      <h2 class="ui-card-title">继续开发</h2>
      <span class="ui-card-note">Entry</span>
    </div>
    <ul class="ui-list">
      <li class="ui-list-item">
        <code>frontend/src</code>
        <span class="ui-faint">页面与组件</span>
      </li>
      <li class="ui-list-item">
        <code>kasumi.config.json</code>
        <span class="ui-faint">命令、权限与窗口</span>
      </li>
      <li class="ui-list-item">
        <code>pnpm ksm dev</code>
        <span class="ui-faint">启动开发宿主</span>
      </li>
    </ul>
  </section>
</template>
