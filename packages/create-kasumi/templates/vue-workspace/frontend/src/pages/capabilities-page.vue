<script setup lang="ts">
import { computed, ref } from 'vue'

import type { RuntimeSnapshot } from '../lib/use-runtime'

interface CommandGroup {
  prefix: string
  commands: string[]
}

const props = defineProps<{ runtime: RuntimeSnapshot }>()

const query = ref('')

const commands = computed(() => props.runtime.capabilities?.commands ?? [])
const plugins = computed(() => props.runtime.capabilities?.plugins ?? [])
const permissions = computed(() => props.runtime.capabilities?.permissions ?? [])

const groups = computed<CommandGroup[]>(() => {
  const needle = query.value.trim().toLowerCase()
  const buckets = new Map<string, string[]>()
  for (const command of commands.value) {
    if (needle.length > 0 && !command.toLowerCase().includes(needle)) {
      continue
    }
    const prefix = command.includes('.') ? command.split('.')[0]! : 'core'
    const bucket = buckets.get(prefix)
    if (bucket) {
      bucket.push(command)
    } else {
      buckets.set(prefix, [command])
    }
  }
  return [...buckets.entries()]
    .map(([prefix, items]) => ({ prefix, commands: [...items].sort() }))
    .sort((left, right) => left.prefix.localeCompare(right.prefix))
})

const visible = computed(() =>
  groups.value.reduce((total, group) => total + group.commands.length, 0)
)
</script>

<template>
  <section class="ui-card" aria-label="命令">
    <div class="ui-card-head">
      <h2 class="ui-card-title">命令</h2>
      <span class="ui-card-note">{{ visible }} / {{ commands.length }}</span>
    </div>
    <input
      v-model="query"
      class="ui-input"
      type="search"
      placeholder="筛选命令名"
      aria-label="筛选命令名"
    />
    <p v-if="groups.length === 0" class="ui-empty">
      {{ commands.length === 0 ? '宿主尚未返回命令列表。' : '没有匹配的命令。' }}
    </p>
    <template v-else>
      <div v-for="group in groups" :key="group.prefix">
        <h3 class="ui-group-title">
          {{ group.prefix }}
          <span>{{ group.commands.length }}</span>
        </h3>
        <ul class="ui-list">
          <li v-for="command in group.commands" :key="command" class="ui-list-item">
            <code>{{ command }}</code>
          </li>
        </ul>
      </div>
    </template>
  </section>

  <section class="ui-card" aria-label="权限">
    <div class="ui-card-head">
      <h2 class="ui-card-title">权限</h2>
      <span class="ui-card-note">{{ permissions.length }}</span>
    </div>
    <p v-if="permissions.length === 0" class="ui-empty">当前应用未申请额外权限。</p>
    <ul v-else class="ui-chips">
      <li v-for="permission in permissions" :key="permission" class="ui-chip">
        {{ permission }}
      </li>
    </ul>
  </section>

  <section class="ui-card" aria-label="插件">
    <div class="ui-card-head">
      <h2 class="ui-card-title">插件</h2>
      <span class="ui-card-note">{{ plugins.length }}</span>
    </div>
    <p v-if="plugins.length === 0" class="ui-empty">宿主未报告插件。</p>
    <ul v-else class="ui-list">
      <li v-for="plugin in plugins" :key="plugin.id" class="ui-list-item">
        <code>{{ plugin.name }}</code>
        <span class="ui-faint">{{ plugin.version }}</span>
        <span class="ui-badge" :data-tone="plugin.enabled ? 'ok' : 'err'">
          {{ plugin.enabled ? '启用' : '停用' }}
        </span>
      </li>
    </ul>
  </section>
</template>
