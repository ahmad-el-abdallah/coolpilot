const token =
  document.querySelector<HTMLMetaElement>('meta[name="coolpilot-token"]')?.content ||
  (import.meta.env.VITE_COOLPILOT_TOKEN as string | undefined) ||
  ''

export class ApiError extends Error {}

async function call<T>(method: string, path: string, body?: unknown): Promise<T> {
  const res = await fetch(`/api${path}`, {
    method,
    headers: { 'X-CoolPilot-Token': token, ...(body !== undefined ? { 'Content-Type': 'application/json' } : {}) },
    body: body !== undefined ? JSON.stringify(body) : undefined,
  })
  const data = await res.json().catch(() => ({}))
  if (!res.ok) throw new ApiError((data as { error?: string }).error || `${res.status} ${res.statusText}`)
  return data as T
}

export const api = {
  get: <T,>(path: string) => call<T>('GET', path),
  post: <T,>(path: string, body: unknown = {}) => call<T>('POST', path, body),
  del: <T,>(path: string) => call<T>('DELETE', path),
}
