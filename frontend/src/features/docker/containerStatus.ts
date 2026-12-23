/** Badge colour of each container status. */
export const STATUS_COLOR: Record<string, 'good' | 'warn' | 'bad' | 'info'> = {
  running: 'good', restarting: 'warn', paused: 'info', exited: 'bad', dead: 'bad', created: 'info',
}

/** "start" -> "started", for the messages after an action. */
export const ACTION_DONE: Record<string, string> = {
  start: 'started', stop: 'stopped', restart: 'restarted', pause: 'paused',
  unpause: 'resumed', kill: 'killed', remove: 'removed',
}
