// Files the user picked or dropped. The player knows them as `web:1`, `web:2`, ... for this visit.
const AUDIO = /\.(mp3|flac|og[ga]|opus|wave?|m4[ab]|mp4|aac|aiff?|aifc|wma|ape|wv|mka|webm|alac|mpc|tta|ac3|mp2|spx|caf|au)$/i
const order = new Intl.Collator(undefined, { numeric: true, sensitivity: 'base' })
const files = new Map()
let count = 0

export const fileOf = src => files.get(src)

/// `picked` is a list of `{ path, file }`.
export function register(picked) {
  const only = picked.length === 1
  const list = picked.filter(p => only || AUDIO.test(p.file.name))
  // An album's own tracks come before its subfolders, each level in natural order.
  list.sort((a, b) => {
    const x = a.path.split('/'), y = b.path.split('/')
    for (let i = 0; ; i++) {
      const lastX = i === x.length - 1, lastY = i === y.length - 1
      if (lastX !== lastY) return lastX ? -1 : 1
      const c = order.compare(x[i], y[i])
      if (c || lastX) return c
    }
  })
  const paths = [], names = []
  for (const { file } of list) {
    const id = `web:${++count}`
    files.set(id, file)
    paths.push(id)
    names.push(file.name)
  }
  return { paths, names }
}

// The input stays in the page until it answers: a loose one can be collected before the dialog opens.
let picker = null
export function pick(folder) {
  picker?.remove()
  return new Promise(done => {
    const input = picker = document.createElement('input')
    input.type = 'file'
    input.hidden = true
    input.multiple = true
    if (folder) input.webkitdirectory = true
    else input.accept = 'audio/*,.flac,.opus,.m4a,.ape,.wv,.wma'
    input.onchange = () => { input.remove(); done([...input.files].map(file => ({ path: file.webkitRelativePath || file.name, file }))) }
    input.oncancel = () => { input.remove(); done(null) }
    document.body.append(input)
    input.click()
  })
}

// Must be called inside the drop event: the browser forgets the items right after it.
export async function dropped(transfer) {
  const roots = [...transfer.items].filter(i => i.kind === 'file').map(i => i.webkitGetAsEntry?.() ?? i.getAsFile()).filter(Boolean)
  const out = []
  const walk = async (entry, path, depth) => {
    if (entry instanceof File) { out.push({ path: entry.name, file: entry }); return }
    if (entry.name.startsWith('.') && depth) return
    if (entry.isFile) {
      const file = await new Promise((ok, no) => entry.file(ok, no)).catch(() => null)
      if (file) out.push({ path: path + entry.name, file })
    } else if (depth < 24) {
      const reader = entry.createReader()
      for (;;) { // a reader hands out at most 100 entries at a time
        const part = await new Promise((ok, no) => reader.readEntries(ok, no)).catch(() => [])
        if (!part.length) break
        for (const e of part) await walk(e, `${path}${entry.name}/`, depth + 1)
      }
    }
  }
  for (const r of roots) await walk(r, '', 0)
  return out
}
