export type ShellStyle = 'glass' | 'studio' | 'paper'
export type ShellDensity = 'classic' | 'compact'
export type ShellTheme = 'system' | 'light' | 'dark'
export type AccentId =
  | 'auto'
  | 'orange'
  | 'blue'
  | 'violet'
  | 'emerald'
  | 'rose'
  | 'amber'

export interface ShellPrefs {
  style: ShellStyle
  density: ShellDensity
  theme: ShellTheme
  accent: AccentId
}

const STORAGE_KEY = 'kasumi:shell'
const STYLES: ShellStyle[] = ['glass', 'studio', 'paper']
const DENSITIES: ShellDensity[] = ['classic', 'compact']
const THEMES: ShellTheme[] = ['system', 'light', 'dark']
const ACCENT_IDS: AccentId[] = [
  'auto',
  'orange',
  'blue',
  'violet',
  'emerald',
  'rose',
  'amber'
]

export const ACCENTS: Array<{ id: AccentId; label: string }> = [
  { id: 'auto', label: '跟随样式' },
  { id: 'orange', label: '珊瑚橙' },
  { id: 'blue', label: '靛蓝' },
  { id: 'violet', label: '紫罗兰' },
  { id: 'emerald', label: '翡翠绿' },
  { id: 'rose', label: '玫瑰红' },
  { id: 'amber', label: '琥珀' }
]

export const DEFAULT_PREFS: ShellPrefs = {
  style: 'glass',
  density: 'classic',
  theme: 'system',
  accent: 'auto'
}

export const STYLE_LABELS: Record<ShellStyle, string> = {
  glass: '玻璃',
  studio: '工作台',
  paper: '纸面'
}

export const STYLE_NOTES: Record<ShellStyle, string> = {
  glass: '半透明面板，浅色与深色都有柔和层次。',
  studio: '中性冷灰，直角分区，信息密度最高。',
  paper: '暖纸底色与细墨线，衬线标题。'
}

export function readPrefs(): ShellPrefs {
  try {
    const raw = window.localStorage.getItem(STORAGE_KEY)
    if (!raw) {
      return DEFAULT_PREFS
    }
    const parsed: unknown = JSON.parse(raw)
    if (typeof parsed !== 'object' || parsed === null) {
      return DEFAULT_PREFS
    }
    const record = parsed as Record<string, unknown>
    return {
      style: pick(record.style, STYLES, DEFAULT_PREFS.style),
      density: pick(record.density, DENSITIES, DEFAULT_PREFS.density),
      theme: pick(record.theme, THEMES, DEFAULT_PREFS.theme),
      accent: pick(record.accent, ACCENT_IDS, DEFAULT_PREFS.accent)
    }
  } catch {
    return DEFAULT_PREFS
  }
}

export function savePrefs(prefs: ShellPrefs): void {
  try {
    window.localStorage.setItem(STORAGE_KEY, JSON.stringify(prefs))
  } catch {
    // 隐私模式下写入失败时保持当前会话可用
  }
}

export function resolveTheme(theme: ShellTheme): 'light' | 'dark' {
  if (theme !== 'system') {
    return theme
  }
  return window.matchMedia('(prefers-color-scheme: dark)').matches
    ? 'dark'
    : 'light'
}

export function applyPrefs(prefs: ShellPrefs): void {
  const root = document.documentElement
  root.dataset.style = prefs.style
  root.dataset.density = prefs.density
  root.dataset.theme = resolveTheme(prefs.theme)
  root.dataset.accent = prefs.accent
}

function pick<T extends string>(
  value: unknown,
  allowed: T[],
  fallback: T
): T {
  return allowed.includes(value as T) ? (value as T) : fallback
}
