import type { ReactNode } from 'react'

// One consistent set: 24px grid, 1.8 stroke, round caps, currentColor.
const Svg = ({ children }: { children: ReactNode }) => (
  <svg viewBox="0 0 24 24" width="1em" height="1em" fill="none" stroke="currentColor" strokeWidth="1.8"
    strokeLinecap="round" strokeLinejoin="round" aria-hidden="true">{children}</svg>
)
export const ICONS = {
  containers: <Svg><path d="M12 3 3.5 7.5v9L12 21l8.5-4.5v-9L12 3z" /><path d="M3.5 7.5 12 12l8.5-4.5M12 12v9" /></Svg>,
  resources: <Svg><path d="M3 20h18" /><rect x="5" y="11" width="3.5" height="7" rx="1" /><rect x="10.25" y="6" width="3.5" height="12" rx="1" /><rect x="15.5" y="13" width="3.5" height="5" rx="1" /></Svg>,
  images: <Svg><rect x="3" y="4" width="18" height="16" rx="2.5" /><circle cx="9" cy="10" r="1.7" /><path d="m21 16-5-5-8 8" /></Svg>,
  networks: <Svg><circle cx="12" cy="5.5" r="2.5" /><circle cx="5.5" cy="18" r="2.5" /><circle cx="18.5" cy="18" r="2.5" /><path d="M12 8v4m0 0-5.2 3.8M12 12l5.2 3.8" /></Svg>,
  volumes: <Svg><ellipse cx="12" cy="6" rx="8" ry="3" /><path d="M4 6v6c0 1.7 3.6 3 8 3s8-1.3 8-3V6" /><path d="M4 12v6c0 1.7 3.6 3 8 3s8-1.3 8-3v-6" /></Svg>,
  system: <Svg><circle cx="12" cy="12" r="3" /><path d="M12 2.5v3M12 18.5v3M2.5 12h3M18.5 12h3M5.3 5.3l2.1 2.1M16.6 16.6l2.1 2.1M18.7 5.3l-2.1 2.1M7.4 16.6l-2.1 2.1" /></Svg>,
  refresh: <Svg><path d="M20 11a8 8 0 0 0-14.3-4.5L4 8.5" /><path d="M4 4v4.5h4.5" /><path d="M4 13a8 8 0 0 0 14.3 4.5L20 15.5" /><path d="M20 20v-4.5h-4.5" /></Svg>,
  play: <Svg><path d="M7 4.5v15l12-7.5-12-7.5z" fill="currentColor" /></Svg>,
  stop: <Svg><rect x="6" y="6" width="12" height="12" rx="2" fill="currentColor" /></Svg>,
  pause: <Svg><rect x="6.5" y="5" width="3.8" height="14" rx="1" fill="currentColor" /><rect x="13.7" y="5" width="3.8" height="14" rx="1" fill="currentColor" /></Svg>,
  restart: <Svg><path d="M20 12a8 8 0 1 1-2.6-5.9" /><path d="M20 4v5h-5" /></Svg>,
  trash: <Svg><path d="M4 7h16M10 11v6M14 11v6M6 7l1 12.5a1.5 1.5 0 0 0 1.5 1.4h7a1.5 1.5 0 0 0 1.5-1.4L18 7M9 7V4.5h6V7" /></Svg>,
  close: <Svg><path d="M6 6l12 12M18 6 6 18" /></Svg>,
  up: <Svg><path d="m6 14 6-6 6 6" /></Svg>,
  down: <Svg><path d="m6 10 6 6 6-6" /></Svg>,
  chevron: <Svg><path d="m9 6 6 6-6 6" /></Svg>,
  power: <Svg><path d="M12 3v9" /><path d="M6.4 6.9a8 8 0 1 0 11.2 0" /></Svg>,
}
