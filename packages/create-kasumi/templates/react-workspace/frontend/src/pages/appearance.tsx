import {
  ACCENTS,
  STYLE_LABELS,
  STYLE_NOTES,
  type ShellDensity,
  type ShellPrefs,
  type ShellStyle,
  type ShellTheme
} from '../lib/prefs'

interface AppearanceProps {
  prefs: ShellPrefs
  onUpdatePrefs: (patch: Partial<ShellPrefs>) => void
}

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

export function AppearancePage({ prefs, onUpdatePrefs }: AppearanceProps) {
  const accentLabel =
    ACCENTS.find((accent) => accent.id === prefs.accent)?.label ?? '跟随样式'

  return (
    <>
      <section className="ui-card" aria-label="视觉样式">
        <div className="ui-card-head">
          <h2 className="ui-card-title">视觉样式</h2>
          <span className="ui-card-note">{STYLE_LABELS[prefs.style]}</span>
        </div>
        <div className="ui-style-grid">
          {styles.map((style) => (
            <button
              key={style}
              type="button"
              className="ui-style-option"
              data-style={style}
              aria-pressed={prefs.style === style}
              onClick={() => onUpdatePrefs({ style })}
            >
              <span className="ui-swatch" aria-hidden="true">
                <span className="ui-swatch-rail" />
                <span className="ui-swatch-stage" />
              </span>
              <span className="ui-style-meta">
                <span className="ui-style-name">{STYLE_LABELS[style]}</span>
                <span className="ui-style-desc">{STYLE_NOTES[style]}</span>
              </span>
            </button>
          ))}
        </div>
      </section>

      <section className="ui-card" aria-label="强调色">
        <div className="ui-card-head">
          <h2 className="ui-card-title">强调色</h2>
          <span className="ui-card-note">{accentLabel}</span>
        </div>
        <div className="app-palette-grid">
          {ACCENTS.map((accent) => (
            <button
              key={accent.id}
              type="button"
              className="app-swatch"
              data-accent-option={accent.id}
              title={accent.label}
              aria-label={accent.label}
              aria-pressed={prefs.accent === accent.id}
              onClick={() => onUpdatePrefs({ accent: accent.id })}
            />
          ))}
        </div>
      </section>

      <section className="ui-card" aria-label="布局与主题">
        <div className="ui-row">
          <span className="ui-row-label">
            <b>侧栏密度</b>
            <span>标准显示名称与计数，紧凑只保留图标。</span>
          </span>
          <div className="ui-seg" role="group" aria-label="侧栏密度">
            {densities.map((density) => (
              <button
                key={density.value}
                type="button"
                aria-pressed={prefs.density === density.value}
                onClick={() => onUpdatePrefs({ density: density.value })}
              >
                {density.label}
              </button>
            ))}
          </div>
        </div>

        <div className="ui-row">
          <span className="ui-row-label">
            <b>明暗主题</b>
            <span>跟随系统时，系统切换会立即同步。</span>
          </span>
          <div className="ui-seg" role="group" aria-label="明暗主题">
            {themes.map((theme) => (
              <button
                key={theme.value}
                type="button"
                aria-pressed={prefs.theme === theme.value}
                onClick={() => onUpdatePrefs({ theme: theme.value })}
              >
                {theme.label}
              </button>
            ))}
          </div>
        </div>
      </section>
    </>
  )
}
