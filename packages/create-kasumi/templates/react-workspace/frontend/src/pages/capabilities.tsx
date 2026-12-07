import { useMemo, useState } from 'react'

import type { RuntimeSnapshot } from '../lib/use-runtime'

interface CapabilitiesProps {
  runtime: RuntimeSnapshot
}

interface CommandGroup {
  prefix: string
  commands: string[]
}

function groupCommands(commands: string[], query: string): CommandGroup[] {
  const needle = query.trim().toLowerCase()
  const groups = new Map<string, string[]>()
  for (const command of commands) {
    if (needle.length > 0 && !command.toLowerCase().includes(needle)) {
      continue
    }
    const prefix = command.includes('.') ? command.split('.')[0]! : 'core'
    const bucket = groups.get(prefix)
    if (bucket) {
      bucket.push(command)
    } else {
      groups.set(prefix, [command])
    }
  }
  return [...groups.entries()]
    .map(([prefix, items]) => ({
      prefix,
      commands: [...items].sort()
    }))
    .sort((left, right) => left.prefix.localeCompare(right.prefix))
}

export function CapabilitiesPage({ runtime }: CapabilitiesProps) {
  const [query, setQuery] = useState('')
  const commands = runtime.capabilities?.commands ?? []
  const groups = useMemo(() => groupCommands(commands, query), [commands, query])
  const visible = groups.reduce((total, group) => total + group.commands.length, 0)
  const plugins = runtime.capabilities?.plugins ?? []
  const permissions = runtime.capabilities?.permissions ?? []

  return (
    <>
      <section className="ui-card" aria-label="命令">
        <div className="ui-card-head">
          <h2 className="ui-card-title">命令</h2>
          <span className="ui-card-note">
            {visible} / {commands.length}
          </span>
        </div>
        <input
          className="ui-input"
          type="search"
          value={query}
          placeholder="筛选命令名"
          aria-label="筛选命令名"
          onChange={(event) => setQuery(event.target.value)}
        />
        {groups.length === 0 ? (
          <p className="ui-empty">
            {commands.length === 0 ? '宿主尚未返回命令列表。' : '没有匹配的命令。'}
          </p>
        ) : (
          groups.map((group) => (
            <div key={group.prefix}>
              <h3 className="ui-group-title">
                {group.prefix}
                <span>{group.commands.length}</span>
              </h3>
              <ul className="ui-list">
                {group.commands.map((command) => (
                  <li className="ui-list-item" key={command}>
                    <code>{command}</code>
                  </li>
                ))}
              </ul>
            </div>
          ))
        )}
      </section>

      <section className="ui-card" aria-label="权限">
        <div className="ui-card-head">
          <h2 className="ui-card-title">权限</h2>
          <span className="ui-card-note">{permissions.length}</span>
        </div>
        {permissions.length === 0 ? (
          <p className="ui-empty">当前应用未申请额外权限。</p>
        ) : (
          <ul className="ui-chips">
            {permissions.map((permission) => (
              <li className="ui-chip" key={permission}>
                {permission}
              </li>
            ))}
          </ul>
        )}
      </section>

      <section className="ui-card" aria-label="插件">
        <div className="ui-card-head">
          <h2 className="ui-card-title">插件</h2>
          <span className="ui-card-note">{plugins.length}</span>
        </div>
        {plugins.length === 0 ? (
          <p className="ui-empty">宿主未报告插件。</p>
        ) : (
          <ul className="ui-list">
            {plugins.map((plugin) => (
              <li className="ui-list-item" key={plugin.id}>
                <code>{plugin.name}</code>
                <span className="ui-faint">{plugin.version}</span>
                <span
                  className="ui-badge"
                  data-tone={plugin.enabled ? 'ok' : 'err'}
                >
                  {plugin.enabled ? '启用' : '停用'}
                </span>
              </li>
            ))}
          </ul>
        )}
      </section>
    </>
  )
}
