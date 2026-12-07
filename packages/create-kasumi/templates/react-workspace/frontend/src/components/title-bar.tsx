import { useEffect, useRef, useState } from 'react'

import { Icon } from './icons'
import type { PageMeta } from '../lib/navigation'
import {
  ACCENTS,
  resolveTheme,
  type ShellPrefs,
  type ShellTheme
} from '../lib/prefs'

interface TitleBarProps {
  appName: string
  page: PageMeta
  platform: string
  prefs: ShellPrefs
  isRefreshing: boolean
  onUpdatePrefs: (patch: Partial<ShellPrefs>) => void
  onRefresh: () => void
}

const themeOrder: ShellTheme[] = ['system', 'light', 'dark']
const themeLabels: Record<ShellTheme, string> = {
  system: '跟随系统',
  light: '浅色',
  dark: '深色'
}

export function TitleBar({
  appName,
  page,
  platform,
  prefs,
  isRefreshing,
  onUpdatePrefs,
  onRefresh
}: TitleBarProps) {
  const [isPaletteOpen, setPaletteOpen] = useState(false)
  const paletteRef = useRef<HTMLDivElement>(null)

  useEffect(() => {
    if (!isPaletteOpen) {
      return
    }
    const handlePointerDown = (event: MouseEvent): void => {
      if (!paletteRef.current?.contains(event.target as Node)) {
        setPaletteOpen(false)
      }
    }
    const handleKeyDown = (event: KeyboardEvent): void => {
      if (event.key === 'Escape') {
        setPaletteOpen(false)
      }
    }
    document.addEventListener('mousedown', handlePointerDown)
    document.addEventListener('keydown', handleKeyDown)
    return () => {
      document.removeEventListener('mousedown', handlePointerDown)
      document.removeEventListener('keydown', handleKeyDown)
    }
  }, [isPaletteOpen])

  const resolved = resolveTheme(prefs.theme)
  const themeIcon =
    prefs.theme === 'system' ? 'monitor' : resolved === 'dark' ? 'moon' : 'sun'
  const nextTheme =
    themeOrder[(themeOrder.indexOf(prefs.theme) + 1) % themeOrder.length] ??
    'system'
  const isCompact = prefs.density === 'compact'

  return (
    <header className="app-titlebar">
      <div className="app-brand">
        <span className="app-brand-mark">
          <Icon name="spark" size={14} />
        </span>
        <span className="app-brand-copy">
          <span className="app-brand-name" translate="no">
            {appName}
          </span>
          <span className="app-brand-sub">{platform}</span>
        </span>
      </div>

      <span className="app-kicker" aria-hidden="true">
        {page.label}
      </span>

      <div className="app-titlebar-actions">
        <button
          type="button"
          className="app-icon-button"
          title="刷新宿主状态"
          aria-label="刷新宿主状态"
          disabled={isRefreshing}
          onClick={onRefresh}
        >
          <Icon name="refresh" size={15} />
        </button>

        <div className="app-palette" data-open={isPaletteOpen} ref={paletteRef}>
          <button
            type="button"
            className="app-icon-button"
            title="强调色"
            aria-label="强调色"
            aria-haspopup="true"
            aria-expanded={isPaletteOpen}
            onClick={() => setPaletteOpen((open) => !open)}
          >
            <Icon name="palette" size={15} />
          </button>
          <div className="app-palette-panel" role="group" aria-label="强调色">
            <span className="app-palette-title">强调色</span>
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
                  onClick={() => {
                    onUpdatePrefs({ accent: accent.id })
                    setPaletteOpen(false)
                  }}
                />
              ))}
            </div>
          </div>
        </div>

        <button
          type="button"
          className="app-icon-button"
          data-role="density"
          title={isCompact ? '展开侧栏' : '收起侧栏'}
          aria-label={isCompact ? '展开侧栏' : '收起侧栏'}
          aria-pressed={isCompact}
          onClick={() =>
            onUpdatePrefs({ density: isCompact ? 'classic' : 'compact' })
          }
        >
          <Icon name="panel" size={15} />
        </button>
        <button
          type="button"
          className="app-icon-button"
          title={`主题：${themeLabels[prefs.theme]}，切换到${themeLabels[nextTheme]}`}
          aria-label={`主题：${themeLabels[prefs.theme]}，切换到${themeLabels[nextTheme]}`}
          onClick={() => onUpdatePrefs({ theme: nextTheme })}
        >
          <Icon name={themeIcon} size={15} />
        </button>
      </div>
    </header>
  )
}
