<script setup lang="ts">
import { computed, ref } from 'vue'

import AppShell from './components/app-shell.vue'
import { findPage, PAGES, type PageId } from './lib/navigation'
import { useRuntime } from './lib/use-runtime'
import { useShellPrefs } from './lib/use-shell-prefs'
import AboutPage from './pages/about-page.vue'
import AppearancePage from './pages/appearance-page.vue'
import CapabilitiesPage from './pages/capabilities-page.vue'
import OverviewPage from './pages/overview-page.vue'

const APP_NAME = '__APP_TITLE__'

const active = ref<PageId>('overview')
const { prefs, updatePrefs } = useShellPrefs()
const { runtime, isRefreshing, refresh } = useRuntime()

const page = computed(() => findPage(active.value))
const commandCount = computed(
  () => runtime.value.capabilities?.commands.length ?? 0
)
const version = computed(() => runtime.value.app?.version ?? '—')
</script>

<template>
  <AppShell
    :app-name="APP_NAME"
    :page="page"
    :pages="PAGES"
    :active="active"
    :runtime="runtime"
    :command-count="commandCount"
    :version="version"
    :prefs="prefs"
    :is-refreshing="isRefreshing"
    @navigate="active = $event"
    @update-prefs="updatePrefs"
    @refresh="refresh"
  >
    <OverviewPage
      v-if="active === 'overview'"
      :runtime="runtime"
      :is-refreshing="isRefreshing"
      @refresh="refresh"
      @navigate="active = $event"
    />
    <CapabilitiesPage v-else-if="active === 'capabilities'" :runtime="runtime" />
    <AppearancePage
      v-else-if="active === 'appearance'"
      :prefs="prefs"
      @update-prefs="updatePrefs"
    />
    <AboutPage v-else :runtime="runtime" :prefs="prefs" />
  </AppShell>
</template>
