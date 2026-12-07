import { useState } from 'react'

import { AppShell } from './components/app-shell'
import { findPage, PAGES, type PageId } from './lib/navigation'
import { useRuntime } from './lib/use-runtime'
import { useShellPrefs } from './lib/use-shell-prefs'
import { AboutPage } from './pages/about'
import { AppearancePage } from './pages/appearance'
import { CapabilitiesPage } from './pages/capabilities'
import { OverviewPage } from './pages/overview'

const APP_NAME = '__APP_TITLE__'

export default function App() {
  const [active, setActive] = useState<PageId>('overview')
  const { prefs, updatePrefs } = useShellPrefs()
  const { runtime, isRefreshing, refresh } = useRuntime()
  const page = findPage(active)
  const commandCount = runtime.capabilities?.commands.length ?? 0
  const version = runtime.app?.version ?? '—'

  return (
    <AppShell
      appName={APP_NAME}
      page={page}
      pages={PAGES}
      active={active}
      onNavigate={setActive}
      runtime={runtime}
      commandCount={commandCount}
      version={version}
      prefs={prefs}
      isRefreshing={isRefreshing}
      onUpdatePrefs={updatePrefs}
      onRefresh={refresh}
    >
      {active === 'overview' ? (
        <OverviewPage
          runtime={runtime}
          isRefreshing={isRefreshing}
          onRefresh={refresh}
          onNavigate={setActive}
        />
      ) : null}
      {active === 'capabilities' ? <CapabilitiesPage runtime={runtime} /> : null}
      {active === 'appearance' ? (
        <AppearancePage prefs={prefs} onUpdatePrefs={updatePrefs} />
      ) : null}
      {active === 'about' ? (
        <AboutPage runtime={runtime} prefs={prefs} />
      ) : null}
    </AppShell>
  )
}
