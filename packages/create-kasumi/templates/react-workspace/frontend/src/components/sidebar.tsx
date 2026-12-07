import { Icon } from './icons'
import type { PageId, PageMeta } from '../lib/navigation'
import type { RuntimeSnapshot } from '../lib/use-runtime'

interface NavigationProps {
  pages: PageMeta[]
  active: PageId
  onNavigate: (id: PageId) => void
}

interface SidebarProps extends NavigationProps {
  runtime: RuntimeSnapshot
  commandCount: number
  version: string
}

const statusText: Record<RuntimeSnapshot['phase'], string> = {
  connecting: '连接中',
  ready: '已连接',
  error: '未连接'
}

const statusTone: Record<RuntimeSnapshot['phase'], string> = {
  connecting: 'warn',
  ready: 'ok',
  error: 'err'
}

export function Sidebar({
  pages,
  active,
  onNavigate,
  runtime,
  commandCount,
  version
}: SidebarProps) {
  return (
    <aside className="app-rail">
      <div className="app-rail-head">导航</div>

      <nav className="app-rail-nav" aria-label="主导航">
        {pages.map((page) => (
          <button
            key={page.id}
            type="button"
            className="app-rail-item"
            aria-current={page.id === active ? 'page' : undefined}
            title={page.label}
            onClick={() => onNavigate(page.id)}
          >
            <Icon name={page.icon} size={16} />
            <span className="app-rail-label">{page.label}</span>
            {page.id === 'capabilities' && commandCount > 0 ? (
              <span className="app-rail-count">{commandCount}</span>
            ) : null}
          </button>
        ))}
      </nav>

      <div className="app-rail-foot">
        <div className="app-status" title={statusText[runtime.phase]}>
          <span className="app-dot" data-tone={statusTone[runtime.phase]} />
          <span className="app-status-text">{statusText[runtime.phase]}</span>
        </div>
        <div className="app-status" title={version}>
          <Icon name="about" size={13} />
          <span className="app-status-text">{version}</span>
        </div>
      </div>
    </aside>
  )
}

export function TabBar({ pages, active, onNavigate }: NavigationProps) {
  return (
    <nav className="app-tabbar" aria-label="主导航">
      {pages.map((page) => (
        <button
          key={page.id}
          type="button"
          className="app-tabbar-item"
          aria-current={page.id === active ? 'page' : undefined}
          onClick={() => onNavigate(page.id)}
        >
          <Icon name={page.icon} size={17} />
          <span>{page.label}</span>
        </button>
      ))}
    </nav>
  )
}
