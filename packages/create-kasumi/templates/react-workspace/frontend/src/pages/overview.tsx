import type { PageId } from '../lib/navigation'
import type { RuntimeSnapshot } from '../lib/use-runtime'

interface OverviewProps {
  runtime: RuntimeSnapshot
  isRefreshing: boolean
  onRefresh: () => void
  onNavigate: (id: PageId) => void
}

const phaseBadge: Record<RuntimeSnapshot['phase'], { text: string; tone: string }> = {
  connecting: { text: '连接中', tone: 'warn' },
  ready: { text: '已连接', tone: 'ok' },
  error: { text: '未连接', tone: 'err' }
}

export function OverviewPage({
  runtime,
  isRefreshing,
  onRefresh,
  onNavigate
}: OverviewProps) {
  const capabilityCount = runtime.capabilities?.commands.length ?? 0
  const permissionCount = runtime.capabilities?.permissions.length ?? 0
  const badge = phaseBadge[runtime.phase]

  return (
    <>
      <div className="ui-metrics">
        <article className="ui-metric">
          <span className="ui-metric-label">Platform</span>
          <strong className="ui-metric-value">
            {runtime.capabilities?.platform ?? '—'}
          </strong>
          <span className="ui-metric-hint">
            {runtime.app?.language ?? '等待宿主响应'}
          </span>
        </article>
        <article className="ui-metric">
          <span className="ui-metric-label">Version</span>
          <strong className="ui-metric-value">
            {runtime.app?.version ?? '—'}
          </strong>
          <span className="ui-metric-hint">{runtime.app?.name ?? '应用信息'}</span>
        </article>
        <article className="ui-metric">
          <span className="ui-metric-label">Commands</span>
          <strong className="ui-metric-value">{capabilityCount}</strong>
          <span className="ui-metric-hint">宿主开放的命令</span>
        </article>
        <article className="ui-metric">
          <span className="ui-metric-label">Permissions</span>
          <strong className="ui-metric-value">{permissionCount}</strong>
          <span className="ui-metric-hint">已授予的权限</span>
        </article>
      </div>

      <section className="ui-card" aria-label="桥接状态">
        <div className="ui-card-head">
          <h2 className="ui-card-title">桥接状态</h2>
          <span className="ui-badge" data-tone={badge.tone}>
            {badge.text}
          </span>
        </div>
        <p className="ui-text">{runtime.message}</p>
        <div className="app-stage-actions ui-actions">
          <button
            type="button"
            className="ui-button"
            disabled={isRefreshing}
            onClick={onRefresh}
          >
            {isRefreshing ? '检查中…' : '重新检查'}
          </button>
          <button
            type="button"
            className="ui-button"
            onClick={() => onNavigate('capabilities')}
          >
            查看能力
          </button>
        </div>
      </section>

      <section className="ui-card" aria-label="继续开发">
        <div className="ui-card-head">
          <h2 className="ui-card-title">继续开发</h2>
          <span className="ui-card-note">Entry</span>
        </div>
        <ul className="ui-list">
          <li className="ui-list-item">
            <code>frontend/src</code>
            <span className="ui-faint">页面与组件</span>
          </li>
          <li className="ui-list-item">
            <code>kasumi.config.json</code>
            <span className="ui-faint">命令、权限与窗口</span>
          </li>
          <li className="ui-list-item">
            <code>pnpm ksm dev</code>
            <span className="ui-faint">启动开发宿主</span>
          </li>
        </ul>
      </section>
    </>
  )
}
