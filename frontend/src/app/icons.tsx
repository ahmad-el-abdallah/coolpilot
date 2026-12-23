import type { ReactNode } from 'react'

const Icon = ({ children }: { children: ReactNode }) => (
  <svg viewBox="0 0 24 24" width="1em" height="1em" aria-hidden="true">{children}</svg>
)

// monochrome bolt: the ⚡ character is drawn as a colour emoji by most fonts
export const BoltIcon = () => (
  <Icon>
    <path fill="currentColor" d="M13.5 2 4 13.5h6.5L9.5 22 20 9.5h-6.8L13.5 2z" />
  </Icon>
)

// monochrome bell: 🔔 is a colour emoji in most fonts
export const BellIcon = () => (
  <Icon>
    <path fill="currentColor" d="M12 22a2.5 2.5 0 0 0 2.45-2h-4.9A2.5 2.5 0 0 0 12 22zm7-6V11a7 7 0 0 0-5.5-6.84V3a1.5 1.5 0 0 0-3 0v1.16A7 7 0 0 0 5 11v5l-2 2v1h18v-1l-2-2z" />
  </Icon>
)

export const DisplaysIcon = () => (
  <Icon>
    <path fill="currentColor" fillRule="evenodd" clipRule="evenodd"
      d="M1 4a2 2 0 0 1 2-2h10a2 2 0 0 1 2 2v8a2 2 0 0 1-2 2H3a2 2 0 0 1-2-2V4zm2 0h10v8H3V4zm8 11h3a2 2 0 0 1 2 2v3a2 2 0 0 1-2 2h-8a2 2 0 0 1-2-2v-1h2v1h8v-3h-3v-2z" />
  </Icon>
)

export const WorkspacesIcon = () => (
  <Icon>
    <path fill="currentColor" d="M3 4h7v7H3V4zm0 9h7v7H3v-7zm9-9h7v7h-7V4zm0 9h7v7h-7v-7z" />
  </Icon>
)

// monochrome crescent moon: 🌙 is a colour emoji in most fonts
export const NightLightIcon = () => (
  <Icon>
    <path fill="currentColor" d="M20.7 15.9A8.7 8.7 0 0 1 9.1 4.3a1 1 0 0 0-1.2-1.3A10 10 0 1 0 22 17.1a1 1 0 0 0-1.3-1.2z" />
  </Icon>
)

// monochrome chip: 💾 is a colour emoji in most fonts
export const ChipIcon = () => (
  <Icon>
    <path fill="currentColor" d="M12 2C6.48 2 2 6.48 2 12s4.48 10 10 10 10-4.48 10-10S17.52 2 12 2zm0 18c-4.42 0-8-3.58-8-8s3.58-8 8-8 8 3.58 8 8-3.58 8-8 8zm-1-13h2v6h-2zm0 8h2v2h-2z"/>
  </Icon>
)

// monochrome whale: 🐳 is a colour emoji in most fonts
export const DockerIcon = () => (
  <Icon>
    <path fill="currentColor" d="M20 6h-3.6c-.3-.8-.9-1.4-1.6-1.7-.5-.2-1-.2-1.5-.1C11.8 4 10 5.2 9 6.6 8.2 5.4 7 4.5 5.5 4c-.8-.3-1.5-.2-2.1.2C2.6 4.7 1.5 5.9 1 7.2.5 8.5.5 10 1.5 11c.3.3.7.5 1.1.5H2v8H1v2h22v-2h-1v-8h-1.5c.4 0 .8-.2 1.1-.5 1-1 1-2.5.5-3.8zM7 10c0-1.1.9-2 2-2s2 .9 2 2-.9 2-2 2-2-.9-2-2zm10 0c0-1.1.9-2 2-2s2 .9 2 2-.9 2-2 2-2-.9-2-2z"/>
  </Icon>
)

// monochrome sparkle: a local AI model
export const OmoAgentIcon = () => (
  <Icon>
    <path fill="currentColor" d="M12 2l2.2 6.3L20.5 10l-6.3 1.7L12 18l-2.2-6.3L3.5 10l6.3-1.7L12 2zm7 12l1.1 2.9L23 18l-2.9 1.1L19 22l-1.1-2.9L15 18l2.9-1.1L19 14z" />
  </Icon>
)

// monochrome folder with code: Vibe
export const VibeIcon = () => (
  <Icon>
    <path fill="none" stroke="currentColor" strokeWidth="1.8" strokeLinecap="round" strokeLinejoin="round"
      d="M3 19V5h6l2 2.5h10V19zM9.5 10.8 7 13.3l2.5 2.5M14.5 10.8l2.5 2.5-2.5 2.5" />
  </Icon>
)

// monochrome file with a cross: wipe files
export const WipeIcon = () => (
  <Icon>
    <path fill="currentColor" d="M6 2h8l5 5v13a2 2 0 0 1-2 2H6a2 2 0 0 1-2-2V4a2 2 0 0 1 2-2zm7 1.5V8h4.5L13 3.5zM8.2 12.2l1.4-1.4 2.4 2.4 2.4-2.4 1.4 1.4-2.4 2.4 2.4 2.4-1.4 1.4-2.4-2.4-2.4 2.4-1.4-1.4 2.4-2.4-2.4-2.4z" />
  </Icon>
)
