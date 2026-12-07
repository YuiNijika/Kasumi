<script setup lang="ts">
import { computed } from 'vue'

import Sidebar from './sidebar.vue'
import TabBar from './tab-bar.vue'
import TitleBar from './title-bar.vue'
import type { PageId, PageMeta } from '../lib/navigation'
import { STYLE_LABELS, type ShellPrefs } from '../lib/prefs'
import type { RuntimeSnapshot } from '../lib/use-runtime'

const props = defineProps<{
  appName: string
  page: PageMeta
  pages: PageMeta[]
  active: PageId
  runtime: RuntimeSnapshot
  commandCount: number
  version: string
  prefs: ShellPrefs
  isRefreshing: boolean
}>()

const emit = defineEmits<{
  navigate: [id: PageId]
  'update-prefs': [patch: Partial<ShellPrefs>]
  refresh: []
}>()

const platform = computed(() => props.runtime.capabilities?.platform ?? '检测中')
const densityLabel = computed(() =>
  props.prefs.density === 'compact' ? '紧凑' : '标准'
)
</script>

<template>
  <div class="app-root">
    <a class="app-skip" href="#main-content">跳到主要内容</a>

    <TitleBar
      :app-name="appName"
      :page="page"
      :platform="platform"
      :prefs="prefs"
      :is-refreshing="isRefreshing"
      @update-prefs="emit('update-prefs', $event)"
      @refresh="emit('refresh')"
    />

    <div class="app-body">
      <Sidebar
        :pages="pages"
        :active="active"
        :runtime="runtime"
        :command-count="commandCount"
        :version="version"
        @navigate="emit('navigate', $event)"
      />

      <section class="app-stage">
        <div class="app-stage-head">
          <div class="app-stage-heading">
            <h1 class="app-stage-title">{{ page.title }}</h1>
            <p class="app-stage-sub">{{ page.description }}</p>
          </div>
        </div>

        <main id="main-content" class="app-stage-scroll" tabindex="-1">
          <div class="app-stage-inner">
            <slot />
          </div>
        </main>

        <div class="app-statusbar">
          <div class="app-statusbar-group">
            <span>{{ platform }}</span>
            <span>{{ commandCount }} 条命令</span>
          </div>
          <div class="app-statusbar-group">
            <span>{{ STYLE_LABELS[prefs.style] }} · {{ densityLabel }}</span>
          </div>
        </div>
      </section>
    </div>

    <TabBar
      :pages="pages"
      :active="active"
      @navigate="emit('navigate', $event)"
    />
  </div>
</template>
