export type BackupInfo = {
  device: string | null; exported: number | null; this_device: string
  profiles: string[]; stability_items: number; stability_on?: boolean; preferences: string[]; warnings: string[]
}
