/*
 * ref_parse.js - parse the dumped map_chunk packet with prismarine-chunk (the
 * reference implementation) and print, per section, how many blocks it finds
 * versus the block_count the server wrote in the packet.
 *
 * Usage: node ref_parse.js [file]
 */
const fs = require('fs')
const Chunk = require('prismarine-chunk')('1.21.8')

const data = fs.readFileSync(process.argv[2] || '../../build/chunk_vanilla.bin')
let p = 0
const i32 = () => { const v = data.readInt32BE(p); p += 4; return v }
const readVarInt = () => {
  let val = 0
  let shift = 0
  while (true) {
    const b = data[p++]
    val |= (b & 0x7f) << shift
    if (!(b & 0x80)) return val
    shift += 7
  }
}
const skip = n => { p += n }

const x = i32()
const z = i32()
const nhm = readVarInt()
for (let i = 0; i < nhm; i++) {
  readVarInt() // type
  const n = readVarInt()
  skip(n * 8)
}
const dataLen = readVarInt()
const chunkData = data.subarray(p, p + dataLen)
console.log(`chunk ${x},${z}  sections blob ${dataLen} bytes`)

const chunk = new Chunk({ minY: -64, worldHeight: 384 })
chunk.load(chunkData, true)

// the block_count values live at the start of each section in the blob
let q = 0
const blockCounts = []
while (q < chunkData.length && blockCounts.length < 24) {
  const declared = chunkData.readUInt16BE(q)
  q += 2
  blockCounts.push(declared)
  const bits = chunkData[q]
  q += 1
  if (bits === 0) {
    readVarIntAt(q); q = readVarIntAt(q).next
    // single value: skip the palette varint
    const r = readVarIntAt(q)
    q = r.next
  } else {
    const r = readVarIntAt(q)
    q = r.next
    for (let i = 0; i < r.value; i++) {
      const e = readVarIntAt(q)
      q = e.next
    }
    const valuesPerLong = Math.floor(64 / bits)
    const longs = Math.ceil(4096 / valuesPerLong)
    q += longs * 8
  }
  // biome container
  const bb = chunkData[q]
  q += 1
  if (bb === 0) {
    const r = readVarIntAt(q)
    q = r.next
  } else {
    const r = readVarIntAt(q)
    q = r.next
    for (let i = 0; i < r.value; i++) {
      const e = readVarIntAt(q)
      q = e.next
    }
    const valuesPerLong = Math.floor(64 / bb)
    const longs = Math.ceil(64 / valuesPerLong)
    q += longs * 8
  }
}

function readVarIntAt (pos) {
  let val = 0
  let shift = 0
  let i = pos
  while (true) {
    const b = chunkData[i++]
    val |= (b & 0x7f) << shift
    if (!(b & 0x80)) return { value: val, next: i }
    shift += 7
  }
}

let mismatch = 0
for (let sec = 0; sec < 24; sec++) {
  const y0 = -64 + sec * 16
  let nonair = 0
  for (let y = 0; y < 16; y++) {
    for (let zz = 0; zz < 16; zz++) {
      for (let xx = 0; xx < 16; xx++) {
        const st = chunk.getBlockStateId({ x: xx, y: y0 + y, z: zz })
        if (st !== 0) nonair++
      }
    }
  }
  const declared = blockCounts[sec] ?? -1
  const ok = nonair === declared
  if (!ok) mismatch++
  console.log(`section ${String(sec).padStart(2)}  declared=${String(declared).padStart(5)}  reference=${String(nonair).padStart(5)}  ${ok ? 'ok' : 'MISMATCH'}`)
}
console.log(`\nsections matching: ${24 - mismatch}/24`)
