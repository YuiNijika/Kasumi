import { STYLE_LABELS, type ShellPrefs } from '../lib/prefs'
import type { RuntimeSnapshot } from '../lib/use-runtime'

interface AboutProps {
  runtime: RuntimeSnapshot
  prefs: ShellPrefs
}

export function AboutPage({ runtime, prefs }: AboutProps) {
  const app = runtime.app
  const rows: Array<{ label: string; value: string }> = [
    { label: '应用', value: app?.name ?? '—' },
    { label: '版本', value: app?.version ?? '—' },
    { label: '平台', value: app?.platform ?? '—' },
    { label: '语言', value: app?.language ?? '—' },
    { label: '宿主', value: 'Kasumi' },
    {
      label: '外观',
      value: `${STYLE_LABELS[prefs.style]} · ${
        prefs.density === 'compact' ? '紧凑' : '标准'
      }`
    }
  ]

  return (
    <section className="ui-card" aria-label="应用信息">
      <div className="ui-card-head">
        <h2 className="ui-card-title">应用信息</h2>
        <span className="ui-card-note">Runtime</span>
      </div>
      <ul className="ui-list">
        {rows.map((row) => (
          <li className="ui-list-item" key={row.label}>
            <span className="ui-key">{row.label}</span>
            <span className="ui-value">{row.value}</span>
          </li>
        ))}
      </ul>
    </section>
  )
}
