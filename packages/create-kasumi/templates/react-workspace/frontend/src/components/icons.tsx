import type { ReactNode, SVGProps } from 'react'

export type IconName =
  | 'overview'
  | 'capabilities'
  | 'appearance'
  | 'about'
  | 'sun'
  | 'moon'
  | 'monitor'
  | 'panel'
  | 'refresh'
  | 'search'
  | 'palette'
  | 'spark'

const shapes: Record<IconName, ReactNode> = {
  overview: (
    <>
      <rect x="3" y="3" width="7.5" height="7.5" rx="1.6" />
      <rect x="13.5" y="3" width="7.5" height="4.5" rx="1.6" />
      <rect x="13.5" y="10.5" width="7.5" height="10.5" rx="1.6" />
      <rect x="3" y="13.5" width="7.5" height="7.5" rx="1.6" />
    </>
  ),
  capabilities: (
    <>
      <path d="m12 3 8.5 4.4L12 11.8 3.5 7.4 12 3Z" />
      <path d="m3.5 12 8.5 4.4 8.5-4.4" />
      <path d="m3.5 16.6 8.5 4.4 8.5-4.4" />
    </>
  ),
  appearance: (
    <>
      <path d="M4 7h9M17 7h3M4 17h3M11 17h9" />
      <circle cx="15" cy="7" r="2.1" />
      <circle cx="9" cy="17" r="2.1" />
    </>
  ),
  about: (
    <>
      <circle cx="12" cy="12" r="8.6" />
      <path d="M12 11.2v5.1" />
      <path d="M12 7.9h.01" />
    </>
  ),
  sun: (
    <>
      <circle cx="12" cy="12" r="4.1" />
      <path d="M12 2.9v2.2M12 18.9v2.2M4.6 4.6l1.6 1.6M17.8 17.8l1.6 1.6M2.9 12h2.2M18.9 12h2.2M4.6 19.4l1.6-1.6M17.8 6.2l1.6-1.6" />
    </>
  ),
  moon: <path d="M20.4 14.3A8.6 8.6 0 0 1 9.7 3.6a8.6 8.6 0 1 0 10.7 10.7Z" />,
  monitor: (
    <>
      <rect x="2.8" y="4.2" width="18.4" height="12.2" rx="2" />
      <path d="M8.8 20h6.4M12 16.4V20" />
    </>
  ),
  panel: (
    <>
      <rect x="3" y="4" width="18" height="16" rx="2.4" />
      <path d="M9.4 4v16" />
    </>
  ),
  refresh: (
    <>
      <path d="M20 11.2A8.1 8.1 0 0 0 6.6 6.4L4 8.9" />
      <path d="M4 4.4v4.6h4.6" />
      <path d="M4 12.8a8.1 8.1 0 0 0 13.4 4.8l2.6-2.5" />
      <path d="M20 19.6v-4.6h-4.6" />
    </>
  ),
  search: (
    <>
      <circle cx="11" cy="11" r="6.4" />
      <path d="m16 16 4.2 4.2" />
    </>
  ),
  palette: (
    <>
      <path d="M12 3.2a8.8 8.8 0 0 0 0 17.6c1.1 0 1.9-.8 1.9-1.8 0-.7-.4-1.1-.4-1.8 0-.8.6-1.4 1.4-1.4h1.6a4.6 4.6 0 0 0 4.6-4.6c0-4.4-4.1-8-9.1-8Z" />
      <circle cx="8.3" cy="9.1" r="1.1" fill="currentColor" stroke="none" />
      <circle cx="12" cy="7" r="1.1" fill="currentColor" stroke="none" />
      <circle cx="15.7" cy="9.1" r="1.1" fill="currentColor" stroke="none" />
    </>
  ),
  spark: (
    <path d="m12 3.2 2.3 6.3 6.5.6-5 4.3 1.6 6.4L12 17.4l-5.4 3.4 1.6-6.4-5-4.3 6.5-.6Z" />
  )
}

type IconProps = {
  name: IconName
  size?: number
} & Omit<SVGProps<SVGSVGElement>, 'name'>

export function Icon({ name, size = 16, ...rest }: IconProps) {
  return (
    <svg
      width={size}
      height={size}
      viewBox="0 0 24 24"
      fill="none"
      stroke="currentColor"
      strokeWidth="1.7"
      strokeLinecap="round"
      strokeLinejoin="round"
      aria-hidden="true"
      focusable="false"
      {...rest}
    >
      {shapes[name]}
    </svg>
  )
}
