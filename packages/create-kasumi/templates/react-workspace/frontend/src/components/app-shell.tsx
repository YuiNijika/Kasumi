import type { ReactNode } from 'react'

import { Sidebar, TabBar } from './sidebar'
import { TitleBar } from './title-bar'
import type { PageId, PageMeta } from '../lib/navigation'
import { STYLE_LABELS, type ShellPrefs } from '../lib/prefs'
import type { RuntimeSnapshot } from '../lib/use-runtime'

interface AppShellProps {
  appName: string
  page: PageMeta
  pages: PageMeta[]
  active: PageId
  onNavigate: (id: PageId) => void
  runtime: RuntimeSnapshot
  commandCount: number
  version: string
  prefs: ShellPrefs
  isRefreshing: boolean
  onUpdatePrefs: (patch: Partial<ShellPrefs>) => void
  onRefresh: () => void
  children: ReactNode
}

export function AppShell({
  appName,
  page,
  pages,
  active,
  onNavigate,
  runtime,
  commandCount,
  version,
  prefs,
  isRefreshing,
  onUpdatePrefs,
  onRefresh,
  children
}: AppShellProps) {
  const platform = runtime.capabilities?.platform ?? '检测中'
  const densityLabel = prefs.density === 'compact' ? '紧凑' : '标准'

  return (
    <div className="app-root">
      <a className="app-skip" href="#main-content">
        跳到主要内容
      </a>

      <TitleBar
        appName={appName}
        page={page}
        platform={platform}
        prefs={prefs}
        isRefreshing={isRefreshing}
        onUpdatePrefs={onUpdatePrefs}
        onRefresh={onRefresh}
      />

      <div className="app-body">
        <Sidebar
          pages={pages}
          active={active}
          onNavigate={onNavigate}
          runtime={runtime}
          commandCount={commandCount}
          version={version}
        />

        <section className="app-stage">
          <div className="app-stage-head">
            <div className="app-stage-heading">
              <h1 className="app-stage-title">{page.title}</h1>
              <p className="app-stage-sub">{page.description}</p>
            </div>
          </div>

          <main
            id="main-content"
            className="app-stage-scroll"
            tabIndex={-1}
          >
            <div className="app-stage-inner">{children}</div>
          </main>

          <div className="app-statusbar">
            <div className="app-statusbar-group">
              <span>{platform}</span>
              <span>{commandCount} 条命令</span>
            </div>
            <div className="app-statusbar-group">
              <span>
                {STYLE_LABELS[prefs.style]} · {densityLabel}
              </span>
            </div>
          </div>
        </section>
      </div>

      <TabBar pages={pages} active={active} onNavigate={onNavigate} />
    </div>
  )
}
