// Two <audio> elements taking turns: one sounds while the other loads the next track.
const SAMPLES = 4096 // player.viz.SIZE

export function createAudio({ resolve, changed, blocked }) {
  let ctx = null, gain = null, meter = null
  let volume = 1, paused = false
  const status = { ended: 0, failed: 0, seekDone: 0 }
  const samples = new Float32Array(SAMPLES)
  const decks = [deck(), deck()]
  let cur = decks[0], next = decks[1]

  function deck() {
    const el = new Audio()
    el.crossOrigin = 'anonymous' // without it the visualizer only hears silence from a server
    const d = { el, node: null, gen: 0, url: '', seek: 0, startAt: 0 }
    el.addEventListener('ended', () => finished(d))
    el.addEventListener('error', () => {
      if (!d.gen || !el.getAttribute('src')) return
      status.failed = d.gen
      changed()
    })
    el.addEventListener('loadedmetadata', () => { if (d.startAt) { el.currentTime = d.startAt; d.startAt = 0 } })
    for (const name of ['seeked', 'playing', 'waiting', 'canplay']) el.addEventListener(name, () => { if (d === cur) changed() })
    return d
  }

  // A context may only start after the user did something, so it is made at the first PLAY.
  function open() {
    if (!ctx) {
      ctx = new AudioContext({ latencyHint: 'playback' })
      gain = new GainNode(ctx, { gain: volume ** 3 })
      meter = new AnalyserNode(ctx, { fftSize: SAMPLES, smoothingTimeConstant: 0 })
      gain.connect(ctx.destination)
      for (const d of decks) {
        d.node = ctx.createMediaElementSource(d.el)
        d.node.connect(meter) // before the volume, so the picture does not shrink with it
        d.node.connect(gain)
      }
    }
    if (ctx.state !== 'running') ctx.resume().catch(() => {})
  }

  function load(d, src, gen) {
    unload(d)
    d.gen = gen
    const { url, own } = resolve(src)
    if (own) d.url = url
    if (!url) { status.failed = gen; queueMicrotask(changed); return }
    d.el.preload = 'auto'
    d.el.src = url
  }
  function unload(d) {
    d.gen = 0
    d.startAt = 0
    d.seek = 0
    d.el.pause()
    if (d.el.getAttribute('src')) { d.el.removeAttribute('src'); d.el.load() }
    if (d.url) { URL.revokeObjectURL(d.url); d.url = '' }
  }
  function sound(d) {
    d.el.play().catch(err => { if (err.name === 'NotAllowedError' && d === cur && d.gen) blocked() })
  }
  function finished(d) {
    if (d !== cur || !d.gen) return
    if (next.gen && next.gen !== status.failed) {
      [cur, next] = [next, cur]
      unload(next)
      if (!paused) sound(cur)
    } else {
      status.ended = d.gen
    }
    changed()
  }

  return {
    play({ src, start_ms, gen }) {
      open()
      unload(next)
      load(cur, src, gen)
      cur.startAt = start_ms / 1000
      paused = false
      if (cur.gen) sound(cur)
    },
    next({ src, gen }) {
      if (src) load(next, src, gen)
      else unload(next)
    },
    stop() { unload(cur); unload(next) },
    pause({ on }) {
      paused = on
      if (!cur.gen) return
      if (on) cur.el.pause()
      else { open(); sound(cur) }
    },
    seek({ ms, gen, seq }) {
      const d = cur.gen === gen ? cur : null
      if (!d) { status.seekDone = seq; return }
      d.seek = seq
      if (d.el.readyState >= 1) d.el.currentTime = ms / 1000
      else d.startAt = ms / 1000
    },
    volume({ v }) {
      volume = v
      if (gain) gain.gain.setTargetAtTime(v ** 3, ctx.currentTime, 0.01)
    },
    status() {
      const el = cur.el
      if (cur.seek && el.readyState >= 1 && !el.seeking) { status.seekDone = cur.seek; cur.seek = 0 }
      const ready = el.readyState >= 3
      return {
        gen: cur.gen, pos: Math.max(0, Math.round(el.currentTime * 1000)), waiting: !!cur.gen && !ready && !el.ended,
        ended: status.ended, failed: status.failed, seekDone: status.seekDone, rate: ctx?.sampleRate ?? 48000,
      }
    },
    samples() {
      if (!meter || !cur.gen || paused) return null
      meter.getFloatTimeDomainData(samples)
      return samples
    },
  }
}
