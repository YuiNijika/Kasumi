export type PageId = 'overview' | 'capabilities' | 'appearance' | 'about'

export interface PageMeta {
  id: PageId
  label: string
  title: string
  description: string
}

const overview: PageMeta = {
  id: 'overview',
  label: '概览',
  title: '概览',
  description: '宿主连接、能力摘要与常用入口。'
}

export const PAGES: PageMeta[] = [
  overview,
  {
    id: 'capabilities',
    label: '能力',
    title: '能力',
    description: '当前宿主开放的命令、权限与插件。'
  },
  {
    id: 'appearance',
    label: '外观',
    title: '外观',
    description: '视觉样式、侧栏密度与明暗主题。'
  },
  {
    id: 'about',
    label: '关于',
    title: '关于',
    description: '应用信息与运行环境。'
  }
]

export function findPage(id: string): PageMeta {
  return PAGES.find((page) => page.id === id) ?? overview
}
