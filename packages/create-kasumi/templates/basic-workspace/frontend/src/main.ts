import { KSM } from 'kasumi-bridge'

import './style.css'
import { findPage, type PageMeta } from './shell/navigation'
import {
  ACCENTS,
  applyPrefs,
  readPrefs,
  savePrefs,
  STYLE_LABELS,
  type AccentId,
  type ShellDensity,
  type ShellPrefs,
  type ShellStyle,
  type ShellTheme
} from './shell/prefs'
import { connecting, fetchRuntime, type RuntimeSnapshot } from './shell/runtime'

KSM.init()

const THEME_ORDER: ShellTheme[] = ['system', 'light', 'dark']
const THEME_LABELS: Record<ShellTheme, string> = {
  system: '跟随系统',
  light: '浅色',
  dark: '深色'
}
const PHASE_LABELS: Record<RuntimeSnapshot['phase'], string> = {
  connecting: '连接中',
  ready: '已连接',
  error: '未连接'
}
const PHASE_TONES: Record<RuntimeSnapshot['phase'], string> = {
  connecting: 'warn',
  ready: 'ok',
  error: 'err'
}

const prefs: ShellPrefs = readPrefs()
let snapshot: RuntimeSnapshot = connecting
let activePage: PageMeta = findPage('overview')
let isPaletteOpen = false

const elements = {
  pageTitle: required('#page-title'),
  pageSub: required('#page-sub'),
  kicker: required('#titlebar-kicker'),
  main: required('#main-content'),
  filter: required<HTMLInputElement>('#command-filter'),
  commandGroups: required('#command-groups'),
  commandTotal: required('#command-total'),
  permissionList: required('#permission-list'),
  permissionCount: required('#permission-count'),
  pluginList: required('#plugin-list'),
  pluginCount: required('#plugin-count'),
  statusBadge: required('#status-badge'),
  statusMessage: required('#status-message'),
  statusDot: required('#status-dot'),
  statusText: required('#status-text'),
  platform: required('#metric-platform'),
  language: required('#metric-language'),
  version: required('#metric-version'),
  appName: required('#metric-name'),
  commandCount: required('#metric-commands'),
  permissionTotal: required('#metric-permissions'),
  brandPlatform: required('#brand-platform'),
  railCommandCount: required('#rail-command-count'),
  railVersion: required('#rail-version'),
  statusbarPlatform: required('#statusbar-platform'),
  statusbarCommands: required('#statusbar-commands'),
  statusbarShell: required('#statusbar-shell'),
  styleNote: required('#style-note'),
  aboutName: required('#about-name'),
  aboutVersion: required('#about-version'),
  aboutPlatform: required('#about-platform'),
  aboutLanguage: required('#about-language'),
  aboutShell: required('#about-shell'),
  recheck: required<HTMLButtonElement>('#recheck'),
  refresh: required<HTMLButtonElement>('#refresh'),
  densityButton: required<HTMLButtonElement>('#density'),
  themeButton: required<HTMLButtonElement>('#theme'),
  palette: required('#palette'),
  paletteToggle: required<HTMLButtonElement>('#palette-toggle'),
  accentNote: required('#accent-note')
}

applyPrefs(prefs)
syncPrefsUi()
bindNavigation()
bindPreferences()

if (new URLSearchParams(window.location.search).has('smoke')) {
  void KSM.ping().then((pong) => {
    if (!pong.pong) {
      throw new Error('宿主返回了无效的连接检查结果。')
    }
    return KSM.app.exit()
  })
} else {
  void connect()
}

async function connect(): Promise<void> {
  elements.recheck.disabled = true
  elements.refresh.disabled = true
  renderRuntime(connecting)

  try {
    renderRuntime(await fetchRuntime())
  } catch (error) {
    renderRuntime({
      phase: 'error',
      message: error instanceof Error ? error.message : '连接宿主失败。',
      app: null,
      capabilities: null
    })
  } finally {
    elements.recheck.disabled = false
    elements.refresh.disabled = false
  }
}

function renderRuntime(next: RuntimeSnapshot): void {
  snapshot = next
  const phase = next.phase
  const capabilities = next.capabilities
  const commandTotal = capabilities?.commands.length ?? 0
  const permissionTotal = capabilities?.permissions.length ?? 0
  const platform = capabilities?.platform ?? '—'

  elements.statusBadge.textContent = PHASE_LABELS[phase]
  elements.statusBadge.dataset.tone = PHASE_TONES[phase]
  elements.statusDot.dataset.tone = PHASE_TONES[phase]
  elements.statusText.textContent = PHASE_LABELS[phase]
  elements.statusMessage.textContent = next.message

  elements.platform.textContent = platform
  elements.language.textContent = next.app?.language ?? '等待宿主响应'
  elements.version.textContent = next.app?.version ?? '—'
  elements.appName.textContent = next.app?.name ?? '应用信息'
  elements.commandCount.textContent = String(commandTotal)
  elements.permissionTotal.textContent = String(permissionTotal)

  elements.brandPlatform.textContent = platform
  elements.railCommandCount.textContent =
    commandTotal > 0 ? String(commandTotal) : ''
  elements.railVersion.textContent = next.app?.version ?? '—'
  elements.statusbarPlatform.textContent = platform
  elements.statusbarCommands.textContent = `${commandTotal} 条命令`
  elements.aboutName.textContent = next.app?.name ?? '—'
  elements.aboutVersion.textContent = next.app?.version ?? '—'
  elements.aboutPlatform.textContent = next.app?.platform ?? '—'
  elements.aboutLanguage.textContent = next.app?.language ?? '—'

  renderCommands()
  renderPermissions()
  renderPlugins()
}

function renderCommands(): void {
  const needle = elements.filter.value.trim().toLowerCase()
  const source = snapshot.capabilities?.commands ?? []
  const groups = new Map<string, string[]>()
  let visible = 0

  for (const command of source) {
    if (needle.length > 0 && !command.toLowerCase().includes(needle)) {
      continue
    }
    const prefix = command.includes('.') ? command.split('.')[0] ?? 'core' : 'core'
    const bucket = groups.get(prefix)
    if (bucket) {
      bucket.push(command)
    } else {
      groups.set(prefix, [command])
    }
    visible += 1
  }

  elements.commandTotal.textContent = `${visible} / ${source.length}`
  elements.commandGroups.replaceChildren()

  if (groups.size === 0) {
    elements.commandGroups.append(
      emptyState(
        source.length === 0 ? '宿主尚未返回命令列表。' : '没有匹配的命令。'
      )
    )
    return
  }

  const prefixes = [...groups.keys()].sort((left, right) =>
    left.localeCompare(right)
  )
  for (const prefix of prefixes) {
    const heading = document.createElement('h3')
    heading.className = 'ui-group-title'
    heading.append(prefix)
    const count = document.createElement('span')
    count.textContent = String(groups.get(prefix)?.length ?? 0)
    heading.append(count)

    const list = document.createElement('ul')
    list.className = 'ui-list'
    const commands = [...(groups.get(prefix) ?? [])].sort()
    for (const command of commands) {
      const item = document.createElement('li')
      item.className = 'ui-list-item'
      const code = document.createElement('code')
      code.textContent = command
      item.append(code)
      list.append(item)
    }

    elements.commandGroups.append(heading, list)
  }
}

function renderPermissions(): void {
  const permissions = snapshot.capabilities?.permissions ?? []
  elements.permissionCount.textContent = String(permissions.length)
  elements.permissionList.replaceChildren()

  if (permissions.length === 0) {
    elements.permissionList.append(emptyState('当前应用未申请额外权限。'))
    return
  }
  for (const permission of permissions) {
    const item = document.createElement('li')
    item.className = 'ui-chip'
    item.textContent = permission
    elements.permissionList.append(item)
  }
}

function renderPlugins(): void {
  const plugins = snapshot.capabilities?.plugins ?? []
  elements.pluginCount.textContent = String(plugins.length)
  elements.pluginList.replaceChildren()

  if (plugins.length === 0) {
    elements.pluginList.append(emptyState('宿主未报告插件。'))
    return
  }
  for (const plugin of plugins) {
    const item = document.createElement('li')
    item.className = 'ui-list-item'

    const name = document.createElement('code')
    name.textContent = plugin.name

    const version = document.createElement('span')
    version.className = 'ui-faint'
    version.textContent = plugin.version

    const badge = document.createElement('span')
    badge.className = 'ui-badge'
    badge.dataset.tone = plugin.enabled ? 'ok' : 'err'
    badge.textContent = plugin.enabled ? '启用' : '停用'

    item.append(name, version, badge)
    elements.pluginList.append(item)
  }
}

function bindNavigation(): void {
  document.querySelectorAll<HTMLElement>('[data-nav]').forEach((element) => {
    element.addEventListener('click', () => {
      showPage(findPage(element.dataset.nav ?? ''))
    })
  })
  showPage(activePage)
}

function showPage(page: PageMeta): void {
  activePage = page
  document.querySelectorAll<HTMLElement>('[data-page]').forEach((section) => {
    section.hidden = section.dataset.page !== page.id
  })
  document
    .querySelectorAll<HTMLElement>('.app-rail-item[data-nav], .app-tabbar-item[data-nav]')
    .forEach((element) => {
      if (element.dataset.nav === page.id) {
        element.setAttribute('aria-current', 'page')
      } else {
        element.removeAttribute('aria-current')
      }
    })

  elements.pageTitle.textContent = page.title
  elements.pageSub.textContent = page.description
  elements.kicker.textContent = page.label
  elements.main.scrollTo({ top: 0 })
}

function bindPreferences(): void {
  document
    .querySelectorAll<HTMLElement>('.ui-style-option')
    .forEach((element) => {
      element.addEventListener('click', () => {
        updatePrefs({ style: (element.dataset.style ?? 'glass') as ShellStyle })
      })
    })

  document
    .querySelectorAll<HTMLElement>('[data-density-option]')
    .forEach((element) => {
      element.addEventListener('click', () => {
        updatePrefs({
          density: (element.dataset.densityOption ?? 'classic') as ShellDensity
        })
      })
    })

  document
    .querySelectorAll<HTMLElement>('[data-theme-option]')
    .forEach((element) => {
      element.addEventListener('click', () => {
        updatePrefs({ theme: (element.dataset.themeOption ?? 'system') as ShellTheme })
      })
    })

  document
    .querySelectorAll<HTMLElement>('[data-accent-option]')
    .forEach((element) => {
      element.addEventListener('click', () => {
        updatePrefs({ accent: (element.dataset.accentOption ?? 'auto') as AccentId })
        setPaletteOpen(false)
      })
    })

  elements.densityButton.addEventListener('click', () => {
    updatePrefs({ density: prefs.density === 'compact' ? 'classic' : 'compact' })
  })
  elements.themeButton.addEventListener('click', () => {
    const index = THEME_ORDER.indexOf(prefs.theme)
    updatePrefs({ theme: THEME_ORDER[(index + 1) % THEME_ORDER.length] ?? 'system' })
  })
  elements.paletteToggle.addEventListener('click', () => {
    setPaletteOpen(!isPaletteOpen)
  })
  document.addEventListener('mousedown', (event) => {
    const target = event.target
    if (
      isPaletteOpen &&
      target instanceof Node &&
      !elements.palette.contains(target)
    ) {
      setPaletteOpen(false)
    }
  })
  document.addEventListener('keydown', (event) => {
    if (event.key === 'Escape' && isPaletteOpen) {
      setPaletteOpen(false)
    }
  })
  elements.refresh.addEventListener('click', () => void connect())
  elements.recheck.addEventListener('click', () => void connect())
  elements.filter.addEventListener('input', () => renderCommands())

  window
    .matchMedia('(prefers-color-scheme: dark)')
    .addEventListener('change', () => {
      if (prefs.theme === 'system') {
        applyPrefs(prefs)
        syncPrefsUi()
      }
    })
}

function updatePrefs(patch: Partial<ShellPrefs>): void {
  Object.assign(prefs, patch)
  applyPrefs(prefs)
  savePrefs(prefs)
  syncPrefsUi()
}

function setPaletteOpen(open: boolean): void {
  isPaletteOpen = open
  elements.palette.dataset.open = String(open)
  elements.paletteToggle.setAttribute('aria-expanded', String(open))
}

function syncPrefsUi(): void {
  const isCompact = prefs.density === 'compact'
  const shellLabel = `${STYLE_LABELS[prefs.style]} · ${isCompact ? '紧凑' : '标准'}`
  const nextTheme =
    THEME_ORDER[(THEME_ORDER.indexOf(prefs.theme) + 1) % THEME_ORDER.length] ??
    'system'

  elements.styleNote.textContent = STYLE_LABELS[prefs.style]
  elements.accentNote.textContent = accentLabel(prefs.accent)
  elements.statusbarShell.textContent = shellLabel
  elements.aboutShell.textContent = shellLabel
  elements.densityButton.setAttribute('aria-pressed', String(isCompact))
  elements.densityButton.title = isCompact ? '展开侧栏' : '收起侧栏'
  elements.densityButton.setAttribute(
    'aria-label',
    isCompact ? '展开侧栏' : '收起侧栏'
  )
  elements.themeButton.title = `主题：${THEME_LABELS[prefs.theme]}，切换到${THEME_LABELS[nextTheme]}`
  elements.themeButton.setAttribute('aria-label', elements.themeButton.title)

  document
    .querySelectorAll<HTMLElement>('.ui-style-option')
    .forEach((element) => {
      element.setAttribute(
        'aria-pressed',
        String(element.dataset.style === prefs.style)
      )
    })
  document
    .querySelectorAll<HTMLElement>('[data-density-option]')
    .forEach((element) => {
      element.setAttribute(
        'aria-pressed',
        String(element.dataset.densityOption === prefs.density)
      )
    })
  document
    .querySelectorAll<HTMLElement>('[data-theme-option]')
    .forEach((element) => {
      element.setAttribute(
        'aria-pressed',
        String(element.dataset.themeOption === prefs.theme)
      )
    })
  document
    .querySelectorAll<HTMLElement>('[data-theme-icon]')
    .forEach((icon) => {
      icon.hidden = icon.dataset.themeIcon !== prefs.theme
    })
  document
    .querySelectorAll<HTMLElement>('[data-accent-option]')
    .forEach((element) => {
      element.setAttribute(
        'aria-pressed',
        String(element.dataset.accentOption === prefs.accent)
      )
    })
}

function accentLabel(accent: AccentId): string {
  return ACCENTS.find((item) => item.id === accent)?.label ?? '跟随样式'
}

function emptyState(text: string): HTMLParagraphElement {
  const element = document.createElement('p')
  element.className = 'ui-empty'
  element.textContent = text
  return element
}

function required<T extends HTMLElement = HTMLElement>(selector: string): T {
  const element = document.querySelector<T>(selector)
  if (!element) {
    throw new Error(`Missing element: ${selector}`)
  }
  return element
}
