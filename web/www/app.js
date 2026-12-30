// Connects the WebAssembly player to the browser: it carries out the player's commands and reports back.
import { start } from './host.js'
import { createAudio } from './audio.js'
import { dropped, fileOf, pick, register } from './files.js'

const STORE = 'blood-player'
const KEYS = {
  Enter: 13, Escape: 27, ' ': 32, ArrowUp: 63232, ArrowDown: 63233, ArrowLeft: 63234, ArrowRight: 63235,
  Delete: 63272, Home: 63273, End: 63275, PageUp: 63276, PageDown: 63277,
}
const IN_TEXT = new Set(['Enter', 'Escape', 'ArrowUp', 'ArrowDown', 'PageUp', 'PageDown'])
const encoder = new TextEncoder(), decoder = new TextDecoder()

let raw, send, surface
let loop = 0, busy = false, saveTimer = 0
let scratch = { ptr: 0, cap: 0 }, wave = 0

const audio = createAudio({
  resolve(src) {
    if (!src.startsWith('web:')) return { url: src, own: false }
    const file = fileOf(src)
    return file ? { url: URL.createObjectURL(file), own: true } : { url: '', own: false }
  },
  changed: () => tick(),
  blocked: () => { say('The browser wants a click first. Press play.'); send(7, 0, 32) },
})

// ---- calls into the module

function room(n) {
  if (n > scratch.cap) {
    if (scratch.ptr) raw.callExport(() => raw.e.blood_free(scratch.ptr, scratch.cap))
    scratch = { ptr: 0, cap: 0 }
    const cap = Math.max(n, 65536)
    scratch = { ptr: raw.alloc(cap), cap }
  }
  return scratch.ptr
}
const give = (data, fn) => raw.guard(() => {
  const bytes = typeof data === 'string' ? encoder.encode(data) : data
  const ptr = room(Math.max(bytes.length, 1))
  new Uint8Array(raw.e.memory.buffer, ptr, bytes.length).set(bytes)
  return raw.callExport(() => fn(ptr, bytes.length))
})
const tell = (kind, data) => give(data, (p, n) => raw.e.player_text(raw.handle, kind, p, n))
const say = text => { tell(2, text); wake() }
function take(kind) {
  return raw.guard(() => {
    room(1)
    const read = () => raw.callExport(() => raw.e.player_take(raw.handle, kind, scratch.ptr, scratch.cap)) >>> 0
    let n = read()
    if (n > scratch.cap) { room(n); n = read() }
    return n ? decoder.decode(new Uint8Array(raw.e.memory.buffer, scratch.ptr, n)) : ''
  })
}

// ---- commands

function run() {
  if (busy) return
  busy = true
  try {
    for (let text; (text = take(0)); ) for (const c of JSON.parse(text).cmds) carryOut(c)
  } finally { busy = false }
}
function carryOut(cmd) {
  const [name, arg] = typeof cmd === 'string' ? [cmd, {}] : Object.entries(cmd)[0]
  switch (name) {
    case 'Play': audio.play(arg); break
    case 'Next': audio.next(arg); break
    case 'Stop': audio.stop(); break
    case 'Pause': audio.pause(arg); break
    case 'Seek': audio.seek(arg); break
    case 'Volume': audio.volume(arg); break
    case 'Open': pick(arg.folder).then(list => { if (list) add(arg.pane, list) }); break
    case 'Http': http(arg); break
    case 'Read': read(arg); break
    case 'Save': if (!saveTimer) saveTimer = setTimeout(save, 800); break
  }
}
function add(pane, list) {
  tell(1, JSON.stringify({ pane, ...register(list) }))
  wake()
}
function save() {
  clearTimeout(saveTimer)
  saveTimer = 0
  try { localStorage.setItem(STORE, take(1)) } catch { /* storage is full or switched off */ }
}
async function http({ id, method, url, headers, body }) {
  let status = 0, text = ''
  try {
    const h = new Headers()
    for (const line of headers.split('\n')) { const at = line.indexOf(':'); if (at > 0) h.set(line.slice(0, at), line.slice(at + 1).trim()) }
    const r = await fetch(url, { method, headers: h, body: body || undefined, credentials: 'omit', signal: AbortSignal.timeout(20000) })
    text = await r.text()
    status = r.status
  } catch (err) {
    status = 0
    text = err.name === 'TimeoutError' ? 'It took too long.'
      : location.protocol === 'https:' && url.startsWith('http:') ? 'This page uses HTTPS, so the browser blocks servers without it.'
      : 'The browser got no answer.'
  }
  give(text, (p, n) => raw.e.player_http(raw.handle, BigInt(id), status, p, n))
  wake()
}
async function read({ id, src, off, len }) {
  const file = fileOf(src)
  const data = file ? new Uint8Array(await file.slice(off, off + len).arrayBuffer().catch(() => new ArrayBuffer(0))) : new Uint8Array(0)
  give(data, (p, n) => raw.e.player_read(raw.handle, BigInt(id), BigInt(file?.size ?? 0), BigInt(off), p, n))
  wake()
}

// ---- the clock

/// Reports the sound, redraws when that changed something, and says whether to go on.
function tick() {
  if (!raw) return false
  const s = audio.status(), data = audio.samples()
  const more = raw.guard(() => {
    wave ||= raw.alloc(4096 * 4)
    if (data) new Float32Array(raw.e.memory.buffer, wave, 4096).set(data)
    return raw.callExport(() => raw.e.player_audio(raw.handle, BigInt(Math.round(performance.now())), BigInt(s.gen), BigInt(s.pos), s.waiting ? 1 : 0,
      BigInt(s.seekDone), BigInt(s.ended), BigInt(s.failed), s.rate, wave, data ? 4096 : 0))
  })
  run()
  if (more) send()
  return !!more
}
let quiet = 0
function frame() {
  // `loop` stays set while this runs, so that nothing below starts a second loop.
  // A short run-on after the last change covers slow starts; a slow beat then clears old notices.
  if (tick()) quiet = 0
  else quiet++
  loop = quiet < 30 ? requestAnimationFrame(frame) : 0
}
function wake() {
  send()
  quiet = 0
  if (!loop) loop = requestAnimationFrame(frame)
}
setInterval(() => { if (raw && !loop && !document.hidden) wake() }, 5500)

// ---- input

function mapKey(e, inText) {
  const mods = (e.ctrlKey || e.metaKey ? 1 : 0) | (e.shiftKey ? 2 : 0) | (e.altKey ? 4 : 0)
  if ((mods & 1) && e.key.toLowerCase() === 'o') return [mods, 111]
  if (inText) return !mods && IN_TEXT.has(e.key) ? [0, KEYS[e.key]] : null
  if (KEYS[e.key]) return [mods, KEYS[e.key]]
  if (e.key.length === 1 && !(mods & 5)) return [mods, e.key.codePointAt(0)]
  return null
}
const place = e => { const b = surface.getBoundingClientRect(); return [e.clientX - b.left, e.clientY - b.top] }
const hover = (x, y) => raw.callExport(() => raw.e.player_hover(raw.handle, x, y))
const hasFiles = e => [...(e.dataTransfer?.types ?? [])].includes('Files')
addEventListener('dragover', e => {
  if (!hasFiles(e)) return
  e.preventDefault()
  e.dataTransfer.dropEffect = 'copy'
  if (raw) { hover(...place(e)); send() }
})
addEventListener('dragleave', e => { if (raw && !e.relatedTarget) { hover(-1, -1); send() } })
addEventListener('drop', e => {
  if (!hasFiles(e)) return
  e.preventDefault()
  if (!raw) return
  const pane = hover(...place(e))
  hover(-1, -1)
  dropped(e.dataTransfer).then(list => add(pane, list))
})
addEventListener('pagehide', () => { if (raw && saveTimer) save() })

if (navigator.mediaSession) {
  const key = code => () => send(7, 0, code.codePointAt(0))
  for (const [name, code] of [['play', ' '], ['pause', ' '], ['nexttrack', 'n'], ['previoustrack', 'p']]) navigator.mediaSession.setActionHandler(name, key(code))
}

await Promise.all(['', 'bold '].map(weight => document.fonts.load(weight + '11px "Geist Mono"'))).catch(() => {})
await start({
  captureScroll: true,
  // A few hundred flat rectangles need no GPU pipeline, and a lost GPU device would end the page.
  canvas2d: true,
  mapKey,
  after: () => { if (raw) { run(); if (!loop) { quiet = 0; loop = requestAnimationFrame(frame) } } },
  ready(host) {
    raw = host.ui.raw
    send = host.send
    surface = host.surface
    let old = null
    try { old = localStorage.getItem(STORE) } catch { /* storage is switched off */ }
    if (!old || !tell(0, old)) {
      const id = [...crypto.getRandomValues(new Uint8Array(8))].map(b => b.toString(16).padStart(2, '0')).join('')
      tell(3, id)
    }
  },
}).catch(err => {
  const p = document.getElementById('error')
  p.hidden = false
  p.textContent = `Blood Player could not start. ${err?.message ?? err}`
})
