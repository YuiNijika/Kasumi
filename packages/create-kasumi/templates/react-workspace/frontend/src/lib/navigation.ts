import type { IconName } from '../components/icons'

export type PageId = 'overview' | 'capabilities' | 'appearance' | 'about'

export interface PageMeta {
  id: PageId
  label: string
  title: string
  description: string
  icon: IconName
}

export const PAGES: PageMeta[] = [
  {
    id: 'overview',
    label: '概览',
    title: '概览',
    description: '宿主连接、能力摘要与常用入口。',
    icon: 'overview'
  },
  {
    id: 'capabilities',
    label: '能力',
    title: '能力',
    description: '当前宿主开放的命令、权限与插件。',
    icon: 'capabilities'
  },
  {
    id: 'appearance',
    label: '外观',
    title: '外观',
    description: '视觉样式、侧栏密度与明暗主题。',
    icon: 'appearance'
  },
  {
    id: 'about',
    label: '关于',
    title: '关于',
    description: '应用信息与运行环境。',
    icon: 'about'
  }
]

export function findPage(id: PageId): PageMeta {
  return PAGES.find((page) => page.id === id) ?? PAGES[0]
}
