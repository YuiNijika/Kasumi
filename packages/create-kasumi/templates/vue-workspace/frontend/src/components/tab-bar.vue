<script setup lang="ts">
import Icon from './icon.vue'
import type { PageId, PageMeta } from '../lib/navigation'

defineProps<{ pages: PageMeta[]; active: PageId }>()
const emit = defineEmits<{ navigate: [id: PageId] }>()
</script>

<template>
  <nav class="app-tabbar" aria-label="主导航">
    <button
      v-for="page in pages"
      :key="page.id"
      type="button"
      class="app-tabbar-item"
      :aria-current="page.id === active ? 'page' : undefined"
      @click="emit('navigate', page.id)"
    >
      <Icon :name="page.icon" :size="17" />
      <span>{{ page.label }}</span>
    </button>
  </nav>
</template>
